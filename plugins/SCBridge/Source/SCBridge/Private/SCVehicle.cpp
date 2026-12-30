// Vehicle parameters and on-demand evaluation of sparse, ordered animation layers.
#include "SCVehicle.h"
#include "Algo/AnyOf.h"
#include "SCMeshes.h"
#include "SCPlantWind.h"
#include "SCClipCatalog.h"
#include "SCAudioSystem.h"
#include "UObject/ObjectSaveContext.h"
#include "Misc/App.h"
#include "Components/SceneComponent.h"
#include "Components/DecalComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "SCMaterialBuilder.h"
#include "SCLights.h"
#include "SCRigComponent.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "Components/StaticMeshComponent.h"
#include "Components/LightComponentBase.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "PhysicsEngine/BodySetup.h"
#include "Engine/SkeletalMesh.h"
ASCVehicle::ASCVehicle()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("VehicleRoot"));
    RootComponent->SetMobility(EComponentMobility::Movable);
}
bool ASCVehicle::PortRelative(const FString& Id, const FString& Helper, const FMatrix& Offset, FTransform& Out) const
{
    const FSCInstanceHelpers* Helpers = InstanceHelpers.Find(Id);
    const FTransform* Frame = Helpers ? Helpers->Frames.Find(Helper) : nullptr;
    if (!Frame) return false;
    // The helper (anchor space) lands on the joint frame plus the port offset; offset axes are the joint's own.
    Out = Frame->Inverse() * FTransform(FSCMeshes::Transform(Offset));
    return true;
}
void ASCVehicle::SetEngineGlow(float Strength)
{
    const float Value = FSCMaterialBuilder::EngineGlowToEmissive(Manifest.EngineGlow, Strength);
    for (UMaterialInstanceDynamic* MID : EngineGlowMaterials)
        if (MID)
        {
            MID->SetScalarParameterValue(TEXT("EmissiveStrength"), Value);
            float ReadBack = -1.f;
            MID->GetScalarParameterValue(FName(TEXT("EmissiveStrength")), ReadBack);
            UE_LOG(LogTemp, Display, TEXT("ENGINE_GLOW control=%g emissive=%g instance=%s parent=%s readback=%g"), Strength, Value,
                   *MID->GetName(), MID->Parent ? *MID->Parent->GetName() : TEXT("none"), ReadBack);
        }
}

void ASCVehicle::MarkDirty(int32 ClipIndex)
{
    for (const auto& Binding : ClipCatalog->Clips[ClipIndex].Bindings)
        DirtyMeshes.Add(Binding.Mesh);
}
double ASCVehicle::ClipPoseCost(const FSCImportedClip& Clip, const FSCClipBinding& Binding, const TArray<FTransform>& Local, double Frame, bool bBackward)
{
    double Cost = 0;
    for (const FSCBoneTrack& T : Binding.Tracks)
    {
        if (!Local.IsValidIndex(T.Bone)) continue;
        const FTransform S = FSCClipSampling::Sample(T, FSCClipSampling::TrackFrame(Clip, T, Frame, bBackward));
        if (T.bRotation) Cost += Local[T.Bone].GetRotation().AngularDistance(S.GetRotation());
        if (T.bPosition) Cost += FVector::Dist(Local[T.Bone].GetTranslation(), S.GetTranslation()) / 100.0;
    }
    return Cost;
}
double ASCVehicle::NearestClipFrame(const FSCImportedClip& Clip, const FSCClipBinding& Binding, const TArray<FTransform>& Local, bool bBackward)
{
    double Best = bBackward ? Clip.LastFrame : 0, BestCost = TNumericLimits<double>::Max();
    for (int32 Step = 0; Step <= Clip.LastFrame; ++Step)
    {
        const int32 Frame = bBackward ? Clip.LastFrame - Step : Step;
        const double Cost = ClipPoseCost(Clip, Binding, Local, Frame, bBackward);
        if (Cost < BestCost - 1e-9)
        {
            BestCost = Cost;
            Best = Frame;
        }
    }
    // Between samples: the playhead is fractional (a door stopped mid-key), so refine around the best key frame in tenths.
    const double Centre = Best;
    for (int32 Step = -9; Step <= 9; ++Step)
    {
        const double Frame = Centre + Step * 0.1;
        if (Step == 0 || Frame < 0 || Frame > Clip.LastFrame) continue;
        const double Cost = ClipPoseCost(Clip, Binding, Local, Frame, bBackward);
        if (Cost < BestCost - 1e-9)
        {
            BestCost = Cost;
            Best = Frame;
        }
    }
    return Best;
}
bool ASCVehicle::AppliesTo(const FSCClipPlayback& P, const USCRigComponent* Rig)
{
    // A targeted entry poses its own rig only (none once that rig is gone); an untargeted one every rig its clip binds, of
    // the characters it plays on.
    return P.bTargeted ? (Rig && P.TargetRig.Get() == Rig)
                      : PlaysOn(P.Contexts, Rig) && (P.ReceiverPorts.IsEmpty() || (Rig && P.ReceiverPorts.Contains(Rig->LoadoutPort))) &&
                        (P.ReceiverOwners.IsEmpty() || FSCImportedClip::ContainsOwner(P.ReceiverOwners, Rig));
}
bool ASCVehicle::PlaysOn(const TArray<FName>& Contexts, const USCRigComponent* Rig)
{
    static const FName Self(TEXT("Self"));
    return Contexts.IsEmpty() || !Rig || Contexts.Contains(Rig->ScopeContext.IsNone() ? Self : Rig->ScopeContext);
}
bool ASCVehicle::IsCoveredOnRig(const FSCClipPlayback& Entry, const USCRigComponent* Rig, int32 OnlyDoor) const
{
    // EvaluateClips layers entries by Order: Entry shows nothing on Rig when later entries there drive every channel it drives.
    const USkeletalMesh* Mesh = Rig ? Rig->GetSkeletalMeshAsset() : nullptr;
    if (!Mesh || !ClipCatalog || !ClipCatalog->Clips.IsValidIndex(Entry.Clip)) return false;
    auto BindingOf = [&](int32 Clip) {
        return ClipCatalog->Clips.IsValidIndex(Clip) ? ClipCatalog->Clips[Clip].Bindings.FindByPredicate([&](const FSCClipBinding& B) { return B.Mesh == Mesh; })
                                                     : nullptr;
    };
    const FSCClipBinding* Own = BindingOf(Entry.Clip);
    if (!Own) return false;
    struct FLaterBinding { const FSCClipBinding* Binding; bool bWholeBone; };
    TArray<FLaterBinding> Later;
    for (const TArray<FSCClipPlayback>* List : {&Playback, &HeldPlayback})
        for (const FSCClipPlayback& Other : *List)
            if (Other.Order > Entry.Order && AppliesTo(Other, Rig))
                if (const FSCClipBinding* B = BindingOf(Other.Clip)) Later.Add({B, Entry.bPreview || Other.bPreview});
    auto Covered = [&](int32 Bone, bool bRotation) {
        return Later.ContainsByPredicate([&](const FLaterBinding& Layer) {
            return Layer.Binding->Tracks.ContainsByPredicate([&](const FSCBoneTrack& T) {
                return T.Bone == Bone && (Layer.bWholeBone ? T.bRotation || T.bPosition : bRotation ? T.bRotation : T.bPosition);
            });
        });
    };
    // OnlyDoor: the channels that door's own open / close clips drive (ClipDrivesDoor's); the entry's others do not count.
    TArray<const FSCClipBinding*> DoorOwn;
    if (Doors.IsValidIndex(OnlyDoor))
    {
        const FSCDoorInteraction& D = Doors[OnlyDoor];
        TArray<int32> Clips = EligibleFragmentClips(D.Fragment, D.OpenTag, D.Rig);
        if (!D.bReverseClose) Clips.Append(EligibleFragmentClips(D.Fragment, D.CloseTag, D.Rig));
        for (const int32 Clip : Clips)
            if (const FSCClipBinding* B = BindingOf(Clip)) DoorOwn.Add(B);
    }
    auto Counts = [&](int32 Bone, bool bRotation) {
        return !Doors.IsValidIndex(OnlyDoor) || DoorOwn.ContainsByPredicate([&](const FSCClipBinding* B) {
            return B->Tracks.ContainsByPredicate([&](const FSCBoneTrack& T) { return T.Bone == Bone && (bRotation ? T.bRotation : T.bPosition); });
        });
    };
    for (const FSCBoneTrack& T : Own->Tracks)
        if ((T.bRotation && Counts(T.Bone, true) && !Covered(T.Bone, true)) || (T.bPosition && Counts(T.Bone, false) && !Covered(T.Bone, false))) return false;
    return true;
}
bool ASCVehicle::StartClip(int32 Index, float Speed, bool bSnap, bool bLast, const TArray<FName>& Scopes, USCRigComponent* Target, double StartFrame,
                           const TArray<FName>& Contexts, const FSCClipPlayback* Preview)
{
    if (!ClipCatalog || !ClipCatalog->Clips.IsValidIndex(Index) || !FMath::IsFinite(Speed)) return false;
    const auto& Clip = ClipCatalog->Clips[Index];
    if (Clip.Bindings.IsEmpty()) return false;
    if (!Clip.ReceiverPorts.IsEmpty())
    {
        if (!Target && Clip.ReceiverPorts.Num() == 1)
        {
            Target = PortRigs.FindRef(Clip.ReceiverPorts[0]).Get();
            if (!Target) return false;
        }
        if (Target && (!Clip.BindingFor(Target) || !PlaysOn(Contexts, Target))) return false;
    }
    else if (Target && !Clip.IsFor(Target)) return false;
    // The same clip on the same target is replaced (on other characters it stays: a hull and its gear legs may play one clip
    // in opposite directions); targeted entries whose rig is gone are dropped.
    auto Covers = [&](const FSCClipPlayback& P) {
        return Contexts.IsEmpty() || (!P.Contexts.IsEmpty() && !P.Contexts.ContainsByPredicate([&](FName C) { return !Contexts.Contains(C); }));
    };
    auto Replaced = [&](const FSCClipPlayback& P) {
        return (P.bTargeted && !P.TargetRig.IsValid()) ||
               (P.Clip == Index && P.bTargeted == (Target != nullptr) && P.TargetRig.Get() == Target && (Target || Covers(P)));
    };
    Playback.RemoveAll(Replaced);
    HeldPlayback.RemoveAll(Replaced);
    FSCClipPlayback P = Preview ? *Preview : FSCClipPlayback{};
    P.Clip = Index;
    P.TargetRig = Target;
    P.bTargeted = Target != nullptr;
    P.Speed = Speed;
    P.Frame = StartFrame >= 0 && !bSnap ? FMath::Clamp(StartFrame, 0.0, double(Clip.LastFrame)) : (bSnap ? bLast : Speed < 0) ? Clip.LastFrame : 0;
    P.bPlaying = !bSnap && Speed != 0 && Clip.LastFrame > 0;
    P.Order = ++NextOrder;
    P.Scopes = Scopes;
    P.ReceiverPorts = Clip.ReceiverPorts;
    if (!Target && Clip.ReceiverPorts.IsEmpty()) P.ReceiverOwners = Clip.Items;
    if (!Target) P.Contexts = Contexts;
    (P.bPlaying ? Playback : HeldPlayback).Add(MoveTemp(P));
    MarkDirty(Index);
    EvaluateClips();
    UpdateTickEnabled();
    return true;
}
ASCVehicle::FOnDoorMotion ASCVehicle::OnDoorMotion;

bool ASCVehicle::HasTravelLeft(const FSCClipPlayback& P) const
{
    // A clip started at the end it plays to (a door already there) does not move anything.
    if (!ClipCatalog || !ClipCatalog->Clips.IsValidIndex(P.Clip)) return false;
    return P.Speed > 0 ? P.Frame < ClipCatalog->Clips[P.Clip].LastFrame : P.Speed < 0 && P.Frame > 0;
}
void ASCVehicle::StartDoorMotion(int32 Door, bool bOpen, uint64 AfterOrder, bool bWasAtEnd)
{
    if (!Doors.IsValidIndex(Door) || !Doors[Door].Rig) return;
    const USCRigComponent* Rig = Doors[Door].Rig;
    // The order's layers on the door's rig: those with travel left in their direction move it; one started at the end it
    // plays to (in Playback until the next tick) or a one-frame clip shows it at the order's end. (A layer authored at
    // speed zero, a pose, is not judged: no door option in the data is one.)
    auto Ours = [&](const FSCClipPlayback& P) {
        return P.Order > AfterOrder && AppliesTo(P, Rig) && P.Speed != 0 && ClipCatalog && ClipCatalog->Clips.IsValidIndex(P.Clip);
    };
    TArray<uint64> Orders;
    bool bAtEnd = false;
    for (const FSCClipPlayback& P : Playback)
        if (Ours(P))
        {
            if (HasTravelLeft(P)) Orders.Add(P.Order);
            else bAtEnd = true;
        }
    for (const FSCClipPlayback& P : HeldPlayback)
        if (Ours(P) && ClipCatalog->Clips[P.Clip].LastFrame <= 0) bAtEnd = true;
    const int32 Previous = DoorMotions.IndexOfByPredicate([&](const FDoorMotion& M) { return M.Door == Door; });
    if (!Orders.IsEmpty())
    {
        if (Previous != INDEX_NONE && DoorMotions[Previous].bOpen == bOpen)
        {
            // The same order again mid-stroke (a lift ordering a closing door closed): the move goes on with the playback
            // just started, and its start effects are not played again.
            DoorMotions[Previous].Orders = MoveTemp(Orders);
            return;
        }
        // A door turned around mid-stroke, or leaving its rest: its previous move is replaced (the new Moved ends what it
        // held).
        if (Previous != INDEX_NONE) DoorMotions.RemoveAt(Previous);
        FDoorMotion Motion;
        Motion.Door = Door;
        Motion.bOpen = bOpen;
        Motion.Rig = const_cast<USCRigComponent*>(Rig);
        Motion.Orders = MoveTemp(Orders);
        DoorMotions.Add(MoveTemp(Motion));
        OnDoorMotion.Broadcast(this, Door, bOpen, EDoorMotion::Moved);
        UpdateTickEnabled();
        return;
    }
    // Nothing moves.
    if (Previous != INDEX_NONE)
    {
        // A move under way: re-ordered at its end it arrives; turned around before it moved it is cancelled.
        const bool bArrives = bAtEnd && DoorMotions[Previous].bOpen == bOpen;
        DoorMotions.RemoveAt(Previous);
        OnDoorMotion.Broadcast(this, Door, bOpen, bArrives ? EDoorMotion::Arrived : EDoorMotion::Cancelled);
        return;
    }
    // At rest: already at the order's end, it keeps its rest (its held loops); otherwise what it held ends.
    if (bWasAtEnd) return;
    OnDoorMotion.Broadcast(this, Door, bOpen, EDoorMotion::Cancelled);
}
void ASCVehicle::CancelDoorMotion(int32 Door)
{
    // Reported with or without a move: a stationary door's rest (its held opened / closed loops) ends too.
    const int32 Index = DoorMotions.IndexOfByPredicate([&](const FDoorMotion& M) { return M.Door == Door; });
    const bool bOpen = Index != INDEX_NONE && DoorMotions[Index].bOpen;
    if (Index != INDEX_NONE) DoorMotions.RemoveAt(Index);
    OnDoorMotion.Broadcast(this, Door, bOpen, EDoorMotion::Cancelled);
}
void ASCVehicle::UpdateDoorMotions(const TSet<uint64>& Ended, const TSet<uint64>& Grounded)
{
    for (int32 I = DoorMotions.Num() - 1; I >= 0; --I)
    {
        FDoorMotion& M = DoorMotions[I];
        bool bVanished = !M.Rig.IsValid(); // its rig gone (an untargeted clip may play on without it)
        bool bGrounded = false;
        M.Orders.RemoveAll([&](uint64 Order) {
            if (Ended.Contains(Order)) return true;
            if (Grounded.Contains(Order)) { bGrounded = true; return true; } // a gangway resting on the ground
            if (Playback.ContainsByPredicate([&](const FSCClipPlayback& P) { return P.Order == Order; })) return false;
            bVanished = true; // stopped without reaching its end (reset, replaced, its rig gone)
            return true;
        });
        if (!M.Orders.IsEmpty() && !bVanished) continue;
        const FDoorMotion Done = M;
        DoorMotions.RemoveAt(I);
        // (A move with an entry gone otherwise is cancelled even if others ended: its pose is not the move's end.) Stopped
        // short of its end by something else (a scope preempting it), the door shows neither end: its recorded target stays
        // (its next order goes the other way, as before) but is unsettled, so sc.Doors.Play does not skip it. A gangway
        // stopped by the ground is settled (RememberGangwayStop).
        if (bVanished) MarkDoorUnsettled(Done.Door);
        if (!Done.Orders.IsEmpty() || bVanished || bGrounded) OnDoorMotion.Broadcast(this, Done.Door, Done.bOpen, EDoorMotion::Cancelled);
        else OnDoorMotion.Broadcast(this, Done.Door, Done.bOpen, EDoorMotion::Arrived);
    }
}

TArray<int32> ASCVehicle::EligibleFragmentClips(FName Fragment, FName Tag, const USCRigComponent* Target) const
{
    // PlayFragmentAt's choice of clips: options of the fragment and tag with weight, bound to the target's mesh, its own
    // geometry's clips when it has any, else the vehicle's and never another item's (BindingFor), aliases (metadata for a
    // canonical animation) left out.
    TArray<int32> Out;
    if (!ClipCatalog) return Out;
    auto Matches = [&](const FSCClipFragment& F) {
        return F.Fragment == Fragment && F.OptionWeight > 0 && (Tag.IsNone() || F.Tags.Contains(Tag) || F.FragmentTags.Contains(Tag)) &&
               PlaysOn(F.Contexts, Target);
    };
    auto OwnClip = [&](const FSCImportedClip& C) {
        return Target && !Target->OwnerEntity.IsEmpty() && FSCImportedClip::SameOwner(C.Owner, Target->OwnerEntity);
    };
    auto Binds = [&](const FSCImportedClip& C) {
        return Target ? C.BindingFor(Target) != nullptr : !C.Bindings.IsEmpty();
    };
    auto Alias = [&](const FSCImportedClip& C, const FSCClipFragment& F) {
        return !F.AnimationNames.Contains(C.Id) && F.AnimationNames.ContainsByPredicate([&](FName Id) {
            return ClipCatalog->Clips.ContainsByPredicate([&](const FSCImportedClip& Other) { return Other.Id == Id; });
        });
    };
    const bool bOwnClips = ClipCatalog->Clips.ContainsByPredicate([&](const FSCImportedClip& C) {
        return Binds(C) && OwnClip(C) && C.Fragments.ContainsByPredicate([&](const FSCClipFragment& F) { return Matches(F) && !Alias(C, F); });
    });
    for (int32 Index = 0; Index < ClipCatalog->Clips.Num(); ++Index)
    {
        const FSCImportedClip& C = ClipCatalog->Clips[Index];
        if (!Binds(C) || (bOwnClips && !OwnClip(C))) continue;
        if (C.Fragments.ContainsByPredicate([&](const FSCClipFragment& F) { return Matches(F) && !Alias(C, F); })) Out.Add(Index);
    }
    return Out;
}

bool ASCVehicle::ClipDrivesDoor(int32 Door, int32 Clip) const
{
    if (!ClipCatalog || !Doors.IsValidIndex(Door) || !Doors[Door].Rig || !ClipCatalog->Clips.IsValidIndex(Clip)) return false;
    const FSCDoorInteraction& D = Doors[Door];
    const FSCClipBinding* Raw = ClipCatalog->Clips[Clip].BindingFor(D.Rig);
    if (!Raw) return false;
    // A channel (bone and rotation / position) the clips the door's own moves play drive (PlayFragmentAt's choice for its
    // rig): its open option, and its close option unless it closes by its transition backwards. Other tags under the same
    // fragment (a latch) and other geometries' clips are not the door.
    TArray<int32> Own = EligibleFragmentClips(D.Fragment, D.OpenTag, D.Rig);
    if (!D.bReverseClose) Own.Append(EligibleFragmentClips(D.Fragment, D.CloseTag, D.Rig));
    for (const int32 OwnIndex : Own)
    {
        const FSCClipBinding* B = ClipCatalog->Clips[OwnIndex].BindingFor(D.Rig);
        if (B && B->Tracks.ContainsByPredicate([&](const FSCBoneTrack& T) {
                return Raw->Tracks.ContainsByPredicate([&](const FSCBoneTrack& R) { return R.Bone == T.Bone && ((R.bRotation && T.bRotation) || (R.bPosition && T.bPosition)); });
            }))
            return true;
    }
    return false;
}

void ASCVehicle::ReconcileDoorStates(int32 Index, const USCRigComponent* Target, bool bEndsAtLast, const FSCClipPlayback* Layer, bool bSettled)
{
    // A clip started outside a door interaction (sc.Vehicle.Clip, a harness, an environment state) on a door's channels: the
    // door's recorded state is what that clip ends in when it is one of the door's own fragments (an open fragment's end is
    // open, its start closed; a close fragment the reverse; a single-procedural transition's end open, its start closed),
    // otherwise unknown (no state: IsDoorOpen reads closed, so a press, a pad or a sensor opens it from the pose it shows).
    if (!ClipCatalog || !ClipCatalog->Clips.IsValidIndex(Index)) return;
    const FSCImportedClip& Clip = ClipCatalog->Clips[Index];
    bool bChanged = false;
    for (int32 DoorIndex = 0; DoorIndex < Doors.Num(); ++DoorIndex)
    {
        const FSCDoorInteraction& D = Doors[DoorIndex];
        USCRigComponent* Rig = D.Rig;
        if (!Rig || (Target && Rig != Target) || (Layer && (!AppliesTo(*Layer, Rig) || IsCoveredOnRig(*Layer, Rig, DoorIndex)))) continue;
        if (!Clip.BindingFor(Rig)) continue;
        // The door's own open / close clip: one PlayFragmentAt would choose for its tag on this rig (not a zero-weight option
        // or another geometry's clip that only shares the tag).
        const bool bOpenClip = EligibleFragmentClips(D.Fragment, D.OpenTag, Rig).Contains(Index);
        const bool bCloseClip = !D.bReverseClose && EligibleFragmentClips(D.Fragment, D.CloseTag, Rig).Contains(Index);
        // Another clip: does it drive a channel the door's own open / close options drive?
        if (!(bOpenClip || bCloseClip) && !ClipDrivesDoor(DoorIndex, Index)) continue;
        const FSCFragmentKey Key(Rig, D.Fragment);
        // Which end of the clip is open: the end its tag's fragment plays it to (an authored negative speed plays it
        // backwards: a reverse-authored open fragment's first frame is open).
        auto Forward = [&](FName Tag) {
            // The fragment entry that plays this clip itself (EligibleFragmentClips' choice), not an alias naming another.
            const FSCClipFragment* F = Clip.Fragments.FindByPredicate([&](const FSCClipFragment& X) {
                return X.Fragment == D.Fragment && X.OptionWeight > 0 && (X.Tags.Contains(Tag) || X.FragmentTags.Contains(Tag)) &&
                       (X.AnimationNames.Contains(Clip.Id) || !X.AnimationNames.ContainsByPredicate([&](FName Id) {
                           return ClipCatalog->Clips.ContainsByPredicate([&](const FSCImportedClip& Other) { return Other.Id == Id; });
                       }));
            });
            return !F || F->Speed >= 0;
        };
        const bool bOpenAtLast = bOpenClip ? Forward(D.OpenTag) : !Forward(D.CloseTag);
        // A running one-shot can report its destination. A mid-travel pose or a repeating clip has no door state.
        const bool bHasTarget = (bOpenClip || bCloseClip) && (bSettled || (Layer && Layer->bPlaying &&
            !Layer->bPaused && Layer->Loop == ESCClipLoop::Once));
        if (bHasTarget) FragmentTargets.Add(Key, (bOpenAtLast == bEndsAtLast) ? D.OpenTag : D.CloseTag);
        else FragmentTargets.Remove(Key);
        if (bSettled || !bHasTarget) UnsettledTargets.Remove(Key);
        else UnsettledTargets.Add(Key);
        // WP-A1: a raw clip on the door's channels takes the door over: its move (and rest) stops. Door effects belong to
        // the door's own state changes (orders, PlayDoor), as the game's door component plays them; a clip plays its own
        // animation events.
        CancelDoorMotion(DoorIndex);
        bChanged = true;
        UE_LOG(LogTemp, Display, TEXT("DOOR_STATE_RAW_CLIP owner=%s fragment=%s clip=%s ends_at_last=%d state=%s"), *Rig->OwnerEntity, *D.Fragment.ToString(),
               *Clip.Id.ToString(), bEndsAtLast, bHasTarget ? *FragmentTargets[Key].ToString() : TEXT("unknown"));
    }
    if (bChanged && !ScreenFaces.IsEmpty()) RefreshPanelScreens();
}
bool ASCVehicle::PlayClip(FName Id)
{
    if (!ClipCatalog) return false;
    const int32 Index = ClipCatalog->Clips.IndexOfByPredicate([&](const FSCImportedClip& C) { return C.Id == Id; });
    if (!StartClip(Index, 1, false, false)) return false;
    ReconcileDoorStates(Index, nullptr, true);
    return true;
}
bool ASCVehicle::SnapClip(FName Id, bool bLast)
{
    if (!ClipCatalog) return false;
    const int32 Index = ClipCatalog->Clips.IndexOfByPredicate([&](const FSCImportedClip& C) { return C.Id == Id; });
    if (!StartClip(Index, 1, true, bLast)) return false;
    ReconcileDoorStates(Index, nullptr, bLast);
    return true;
}
bool ASCVehicle::PlayClipAt(int32 Index, USCRigComponent* Target, float Speed)
{
    if (!StartClip(Index, Speed, false, false, {}, Target)) return false;
    ReconcileDoorStates(Index, Target, Speed > 0); // held at speed zero: its first frame, as a snap to it

    return true;
}
bool ASCVehicle::SnapClipAt(int32 Index, USCRigComponent* Target, bool bLast)
{
    if (!StartClip(Index, 1, true, bLast, {}, Target)) return false;
    ReconcileDoorStates(Index, Target, bLast);
    return true;
}
namespace
{
/** Whether two fragment options want one scope; one without a list may want any. */
bool Conflicts(const TArray<FName>& A, const TArray<FName>& B)
{
    return A.IsEmpty() || B.IsEmpty() || A.ContainsByPredicate([&](FName Scope) { return B.Contains(Scope); });
}

bool MatchesFragmentOrder(const FSCClipFragment& F, FName Fragment, FName Tag)
{
    return F.Fragment == Fragment && F.OptionWeight > 0 && (Tag.IsNone() || F.Tags.Contains(Tag) || F.FragmentTags.Contains(Tag));
}
}

bool ASCVehicle::HasSoundOnlyFragmentAt(FName Fragment, FName Tag, const USCRigComponent* Rig) const
{
    return Rig && ClipCatalog && ClipCatalog->SoundOnlyFragments.ContainsByPredicate([&](const FSCClipFragment& F) {
        return MatchesFragmentOrder(F, Fragment, Tag) && PlaysFragmentOn({}, F.Contexts, F.Owner, Rig);
    });
}

bool ASCVehicle::PlayFragment(FName Fragment, FName Tag)
{
    return PlayFragmentAt(Fragment, Tag, nullptr);
}
bool ASCVehicle::PlayFragmentAt(FName Fragment, FName Tag, USCRigComponent* Target, float SpeedScale, ESCFragmentStart Start)
{
    if (!ClipCatalog) return false;
    struct FOption
    {
        FString Key;
        float Weight = 1;
        TArray<FName> Scopes, Contexts;
        const FSCClipFragment* Fragment = nullptr;
        TMap<int32, float> Clips;
    };
    TArray<FOption> Options;
    const uint64 OrderBefore = NextOrder;
    auto Matches = [&](const FSCClipFragment& F) {
        return MatchesFragmentOrder(F, Fragment, Tag) && PlaysOn(F.Contexts, Target);
    };
    auto OptionOf = [&](const FSCClipFragment& F, bool bSoundOnly) -> FOption& {
        const FString& Id = F.OptionId.IsEmpty() ? F.Json : F.OptionId;
        const FString Key = bSoundOnly ? F.Owner + TEXT("|") + Id : Id;
        if (FOption* Option = Options.FindByPredicate([&](const FOption& O) { return O.Key == Key; })) return *Option;
        FOption& Option = Options.AddDefaulted_GetRef();
        Option.Key = Key;
        Option.Weight = F.OptionWeight;
        Option.Scopes = F.Scopes;
        Option.Contexts = F.Contexts;
        Option.Fragment = &F;
        return Option;
    };
    // Geometries that share bone names bind each other's clips (the C2's hold and top lift doors): a rig plays the clips
    // authored for its own geometry (the clip's owner) when it has any, else the vehicle's, never another item's (BindingFor).
    auto OwnClip = [&](const FSCImportedClip& C) {
        return Target && !Target->OwnerEntity.IsEmpty() && FSCImportedClip::SameOwner(C.Owner, Target->OwnerEntity);
    };
    auto Binds = [&](const FSCImportedClip& C) {
        return Target ? C.BindingFor(Target) != nullptr : !C.Bindings.IsEmpty();
    };
    // An alias keeps metadata but plays its canonical animation; only what would play counts for the preference.
    auto Alias = [&](const FSCImportedClip& C, const FSCClipFragment& F) {
        return !F.AnimationNames.Contains(C.Id) && F.AnimationNames.ContainsByPredicate([&](FName Id) {
            return ClipCatalog->Clips.ContainsByPredicate([&](const FSCImportedClip& Other) { return Other.Id == Id; });
        });
    };
    const bool bOwnClips = ClipCatalog->Clips.ContainsByPredicate([&](const FSCImportedClip& C) {
        return Binds(C) && OwnClip(C) && C.Fragments.ContainsByPredicate([&](const FSCClipFragment& F) { return Matches(F) && !Alias(C, F); });
    });
    for (int32 Index = 0; Index < ClipCatalog->Clips.Num(); ++Index)
    {
        const auto& C = ClipCatalog->Clips[Index];
        if (!Binds(C) || (bOwnClips && !OwnClip(C))) continue;
        for (const auto& F : C.Fragments)
        {
            if (!Matches(F)) continue;
            // Aliases keep metadata, but play the canonical animation only once.
            if (Alias(C, F)) continue;
            OptionOf(F, false).Clips.Add(Index, F.Speed * SpeedScale);
        }
    }
    for (const FSCClipFragment& F : ClipCatalog->SoundOnlyFragments)
        if (MatchesFragmentOrder(F, Fragment, Tag) && (!Target || PlaysFragmentOn({}, F.Contexts, F.Owner, Target)))
            OptionOf(F, true);
    int32 OppositeDoorClip = INDEX_NONE;
    const FSCDoorRecord* DoorRecord = Target ? DoorRecords.Find(Target) : nullptr;
    if (DoorRecord && DoorRecord->Door.bValid && Options.Num() == 1 && Options[0].Clips.Num() == 1 && !Options[0].Scopes.IsEmpty())
        if (const FSCDoorInteraction* Door = Doors.FindByPredicate([&](const FSCDoorInteraction& D) {
                return D.Rig.Get() == Target && D.Fragment == Fragment && !D.bReverseClose && (D.OpenTag == Tag || D.CloseTag == Tag);
            }))
        {
            const TArray<int32> Opposite = EligibleFragmentClips(Fragment, Tag == Door->OpenTag ? Door->CloseTag : Door->OpenTag, Target);
            if (Opposite.Num() == 1) OppositeDoorClip = Opposite[0];
        }
    // Weighted alternatives compete for scopes; disjoint scope groups can run together.
    // A reproducible actor-local random stream makes option selection testable.
    bool Found = false;
    const bool bHold = Start == ESCFragmentStart::HoldFirst || Start == ESCFragmentStart::HoldLast;
    struct FSpan
    {
        double Skipped = 0, Rest = 0; // seconds of the clip left out at its start, and left to play
        bool bGoesOn = false;         // it was on its way there, or at its end, already
    };
    TMap<int32, FSpan> Spans; // of the clips started here
    while (!Options.IsEmpty())
    {
        Options.Sort([](const FOption& A, const FOption& B) { return A.Key < B.Key; });
        double Total = 0;
        for (const auto& O : Options)
            Total += O.Weight;
        double Draw = FragmentRandom.FRand() * Total;
        int32 Choice = Options.Num() - 1;
        for (int32 I = 0; I < Options.Num(); ++I)
        {
            Draw -= Options[I].Weight;
            if (Draw < 0)
            {
                Choice = I;
                break;
            }
        }
        const FOption Selected = Options[Choice];
        for (int32 I = Playback.Num() - 1; I >= 0; --I)
            if (!Playback[I].bPreview && Playback[I].bTargeted == (Target != nullptr) && Playback[I].TargetRig.Get() == Target &&
                Conflicts(Selected.Scopes, Playback[I].Scopes))
            {
                // WP-A1: an unfinished clip frozen here leaves the doors whose channels it drives short of the target it
                // recorded (a door order's or a raw clip's): unsettled until a new target is recorded for them. (A clip later
                // entries cover on the door's channels shows nothing of the door: freezing it changes no door pose.)
                for (int32 D = 0; D < Doors.Num(); ++D)
                    if (const USCRigComponent* DoorRig = Doors[D].Rig; DoorRig && AppliesTo(Playback[I], DoorRig) && ClipDrivesDoor(D, Playback[I].Clip) &&
                                                                       HasTravelLeft(Playback[I]) && !IsCoveredOnRig(Playback[I], DoorRig, D))
                        UnsettledTargets.Add(FSCFragmentKey(DoorRig, Doors[D].Fragment));
                Playback[I].bPlaying = false;
                HeldPlayback.Add(Playback[I]);
                Playback.RemoveAt(I);
            }
        TArray<int32> Indices;
        Selected.Clips.GetKeys(Indices);
        Indices.Sort();
        TOptional<double> Skipped; // seconds of the option left out at its start, by the clip that leaves out least
        double Rest = 0;           // and those left to play, by the clip that has most
        bool bGoesOn = true;       // all its clips do
        auto Count = [&](const FSpan& Span) {
            Skipped = FMath::Min(Skipped.Get(Span.Skipped), Span.Skipped);
            Rest = FMath::Max(Rest, Span.Rest);
            bGoesOn &= Span.bGoesOn;
        };
        for (int32 Index : Indices)
        {
            const float Speed = Selected.Clips[Index];
            // Two options of disjoint scopes with one clip for the same characters: one playback, in the scopes of both.
            auto Started = [&](const FSCClipPlayback& P) { return P.Order > OrderBefore && P.Clip == Index && P.Speed == Speed && P.Contexts == Selected.Contexts; };
            FSCClipPlayback* Shared = Playback.FindByPredicate(Started);
            if (!Shared) Shared = HeldPlayback.FindByPredicate(Started);
            if (Shared)
            {
                for (const FName Scope : Selected.Scopes) Shared->Scopes.AddUnique(Scope);
                Count(Spans.FindRef(Index));
                continue;
            }
            double From = -1;
            // From the rig's current pose: the frame of this clip nearest to what the rig shows now (a door turned around
            // mid-stroke, or one whose rest pose is not its clip's first frame), so nothing snaps.
            // The same clip already on the rig (a transition turned around) continues from its exact playhead, but only while
            // that playhead is what the rig shows, sampled in the direction it will now play. A held layer a later clip covers
            // (an open/close door's Open under the Close that followed it, or the rest pose's Close under an Open) is a stale
            // playhead: resuming it would snap the door to that clip's end with no frame played (and no sound). A clip whose
            // sources differ in length samples other keys at the same playhead once reversed. Otherwise the nearest frame.
            const FSCClipBinding* TargetBinding = ClipCatalog->Clips[Index].BindingFor(Target);
            const FSCClipPlayback* Same = nullptr;
            for (const TArray<FSCClipPlayback>* List : {&Playback, &HeldPlayback})
                for (const FSCClipPlayback& P : *List)
                    if (P.Clip == Index && AppliesTo(P, Target) && (!Same || P.Order > Same->Order)) Same = &P;
            constexpr double ShownCost = 1e-4; // rad + m over the clip's channels: the same pose to sampling precision
            const TCHAR* FromWhat = TEXT("begin");
            FSpan Span;
            if (Start == ESCFragmentStart::CurrentPose && TargetBinding)
            {
                const FSCImportedClip& C = ClipCatalog->Clips[Index];
                if (Same && ClipPoseCost(C, *TargetBinding, Target->LocalPose, Same->Frame, Speed < 0) < ShownCost)
                {
                    From = Same->Frame;
                    FromWhat = TEXT("playhead");
                    Span.bGoesOn = Same->Speed * Speed > 0;
                }
                else
                {
                    From = NearestClipFrame(C, *TargetBinding, Target->LocalPose, Speed < 0);
                    FromWhat = TEXT("nearest_pose");
                }
            }
            if (Start == ESCFragmentStart::CurrentPose)
                UE_LOG(LogTemp, Display, TEXT("DOOR_CLIP_START owner=%s rig=%s fragment=%s tag=%s clip=%s from=%.2f last=%d speed=%.2f start=%s"),
                       Target ? *Target->OwnerEntity : TEXT("-"), Target ? *Target->GetName() : TEXT("-"), *Fragment.ToString(), *Tag.ToString(), *ClipCatalog->Clips[Index].Id.ToString(), From,
                       ClipCatalog->Clips[Index].LastFrame, Speed, FromWhat);
            const FSCImportedClip& Clip = ClipCatalog->Clips[Index];
            const double Frames = From < 0 ? 0 : Speed > 0 ? From : Clip.LastFrame - From, PerSecond = FMath::Max(Clip.Fps * FMath::Abs(Speed), UE_SMALL_NUMBER);
            Span.Skipped = Frames / PerSecond;
            Span.Rest = (Clip.LastFrame - Frames) / PerSecond;
            Count(Spans.Add(Index, Span));
            // Held at the start or the end of play: a fragment that plays its clip backwards (speed < 0) ends at frame 0.
            Found |= StartClip(Index, Speed, bHold, (Start == ESCFragmentStart::HoldLast) == (Speed >= 0), Selected.Scopes, Target, From, Selected.Contexts);
        }
        // A door action replacing the same scopes leaves missing channels at bind, as the client's full animation
        // sampler does (StarCitizen.exe 4.10.201.48085 sub_146b190b0). Keep the old pose until CurrentPose has sampled it.
        if (Found && OppositeDoorClip != INDEX_NONE && HeldPlayback.RemoveAll([&](const FSCClipPlayback& P) {
                return P.Order <= OrderBefore && P.Clip == OppositeDoorClip && P.TargetRig.Get() == Target && !P.bPreview &&
                       !P.Scopes.ContainsByPredicate([&](FName S) { return !Selected.Scopes.Contains(S); }) &&
                       !Selected.Scopes.ContainsByPredicate([&](FName S) { return !P.Scopes.Contains(S); });
            }))
        {
            MarkDirty(OppositeDoorClip);
            EvaluateClips();
        }
        // An order repeated (a door sensor's) goes on with the sounds that it has, and one for the pose it shows already has none.
        const bool bSoundOnly = Indices.IsEmpty();
        const FSCFragmentKey Key(Target, Fragment);
        const bool bRepeated = bSoundOnly
            ? Start == ESCFragmentStart::CurrentPose && SoundOnlyOrders.ContainsByPredicate([&](const FSoundOnlyOrder& Order) {
                return Order.Target == Key && Order.bTargeted == (Target != nullptr) && Order.Tag == Tag &&
                    Order.Owner == Selected.Fragment->Owner && Order.Scopes == Selected.Scopes;
            })
            : bGoesOn && FragmentSounds.ContainsByPredicate([&](const FSCFragmentSoundPlay& P) {
                return !P.Clips.IsEmpty() && P.Option == Selected.Key && P.bTargeted == (Target != nullptr) && P.TargetRig.Get() == Target;
            });
        // A pose that is only held takes the scopes in silence.
        if (!bRepeated)
        {
            const bool bSilent = bHold || (!bSoundOnly && Rest < 1e-3);
            StartFragmentSounds(*Selected.Fragment, Indices, Target, bSilent ? 0 : SpeedScale, Skipped.Get(0));
            if (bSoundOnly && Start != ESCFragmentStart::HoldFirst)
                SoundOnlyOrders.Add({Key, Target != nullptr, Tag, Selected.Fragment->Owner, Selected.Scopes, Selected.Contexts});
        }
        if (bSoundOnly)
        {
            FragmentTargets.Add(Key, Tag);
            Found = true;
        }
        Options.RemoveAll([&](const FOption& O) { return Conflicts(Selected.Scopes, O.Scopes); });
    }
    if (Found)
    {
        // Record the played state on every rig instance this call actually drove (entries started
        // above), so per-door state and the orbit toggle follow what is posed.
        if (!Target) FragmentTargets.Add({nullptr, Fragment}, Tag);
        auto Record = [&](const FSCClipPlayback& P) {
            if (P.Order <= OrderBefore) return;
            for (USCRigComponent* Rig : Rigs)
                if (AppliesTo(P, Rig) &&
                    ClipCatalog->Clips[P.Clip].Bindings.ContainsByPredicate([&](const FSCClipBinding& B) { return B.Mesh == Rig->GetSkeletalMeshAsset(); }))
                {
                    FragmentTargets.Add({Rig, Fragment}, Tag);
                    UnsettledTargets.Remove({Rig, Fragment});
                }
        };
        for (const auto& P : Playback) Record(P);
        for (const auto& P : HeldPlayback) Record(P);
        // WP-A1: a fragment played outside a door order (a command, a harness, a rest pose) takes over the doors whose
        // channels its new layers drive on their rigs: their moves (and rest holds) stop. Door effects come from door orders
        // (PlayDoor) only; a layer on other bones of the same rig leaves the door alone.
        for (int32 D = 0; D < Doors.Num(); ++D)
            if (D != OrderingDoor) // the ordered door reports its own move (PlayDoor); another door it drives stops
            {
                const USCRigComponent* Rig = Doors[D].Rig;
                auto Drives = [&](const FSCClipPlayback& P) { return P.Order > OrderBefore && Rig && AppliesTo(P, Rig) && ClipDrivesDoor(D, P.Clip); };
                if (!Playback.ContainsByPredicate(Drives) && !HeldPlayback.ContainsByPredicate(Drives)) continue;
                CancelDoorMotion(D);
                // Another fragment took the door's channels: its recorded state is no longer what it shows (unsettled).
                if (Fragment != Doors[D].Fragment) UnsettledTargets.Add(FSCFragmentKey(Rig, Doors[D].Fragment));
            }
    }
    if (Found && !ScreenFaces.IsEmpty()) RefreshPanelScreens(); // WP-I1 I1-3: the pads of a door that starts moving
    return Found;
}
bool ASCVehicle::IsFragmentOpen(FName Fragment, const USCRigComponent* Rig) const
{
    return FragmentTargets.FindRef({Rig, Fragment}) == FName(TEXT("Open"));
}
bool ASCVehicle::ToggleClip(FName Fragment, FName OpenTag, FName CloseTag)
{
    return PlayFragment(Fragment, FragmentTargets.FindRef({nullptr, Fragment}) == OpenTag ? CloseTag : OpenTag);
}
void ASCVehicle::ResetPose()
{
    ResetPoseInternal(true);
}
void ASCVehicle::ResetPreviewPose()
{
    ResetPoseInternal(false);
}
void ASCVehicle::ResetPoseInternal(bool bDoorRestPoses)
{
    for (int32 D = 0; D < Doors.Num(); ++D) CancelDoorMotion(D); // every move and rest hold stops (WP-A1)
    Playback.Reset();
    HeldPlayback.Reset();
    if (USCAudioSubsystem* Audio = USCAudioSubsystem::Get(this))
        for (const FSCFragmentSoundPlay& P : FragmentSounds) Audio->Stop(P.Post, 0.05f);
    FragmentSounds.Reset();
    SoundOnlyOrders.Reset();
    DirtyMeshes.Reset();
    FragmentTargets.Reset();
    UnsettledTargets.Reset();
    SensorDoorStates.Reset(); // a door a sensor opened is back at rest: no pending exit closes it later
    if (FArbiterSession* S = Grants()) S->SensorOpened.Reset();
    UpdateTickEnabled();
    for (USCRigComponent* Rig : Rigs)
        Rig->ResetPose();
    if (bDoorRestPoses) ApplyDoorRestPoses();
    StopLoadingPlatforms();
    ++PoseGeneration; // WP-N5b: the granted door states are presented again (the arbiter's door watch)
    // A lift whose doors were opening or open has them at rest now: it drives them open again (else it waits for them forever).
    for (const TSharedPtr<FSCLift>& Lift : Lifts) Lift->ReopenDoorsAfterReset();
    if (!ScreenFaces.IsEmpty()) RefreshPanelScreens(); // WP-I1 I1-3: every door is back at rest
}
void ASCVehicle::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Unseen.IsEmpty())
    {
        // The frame since the last call made the proxies marked in it: twice as many at most, half as many at least.
        constexpr double FrameGoal = 0.05;
        const double Now = FPlatformTime::Seconds();
        if (LastAppear > 0)
            AppearCount = FMath::Clamp(int32(AppearCount * FMath::Clamp(FrameGoal / (Now - LastAppear), 0.5, 2.0)), 100, 2000);
        LastAppear = Now;
        Appear(AppearCount);
        if (GetWorld()->IsPaused())
        {
            if (Unseen.IsEmpty()) UpdateTickEnabled();
            return;
        }
    }
    if (DeltaSeconds <= 0) return;
    FSCLights::TickStyles(this);
    // Lifts first (pre-physics, before the riders' movement: FSCLift moves the carriage anchor, doors start here).
    for (const TSharedPtr<FSCLift>& Lift : Lifts) Lift->Tick(DeltaSeconds);
    ReleaseIdleLifts(); // WP-N5b: an idle lift's grant goes back
    if (!FloorPanels.IsEmpty()) RefreshFloorPanels(); // WP-P5 floor panel: the lift's state on its panels
    // A targeted entry whose rig is gone poses nothing (it is not an untargeted layer for the rigs sharing its mesh).
    auto Orphaned = [](const FSCClipPlayback& P) { return P.bTargeted && !P.TargetRig.IsValid(); };
    Playback.RemoveAll(Orphaned);
    HeldPlayback.RemoveAll(Orphaned);
    RestoreCargoDoorLocks();
    TickFragmentSounds(DeltaSeconds);
    if (!ClipCatalog || Playback.IsEmpty())
    {
        UpdateDoorMotions({}); // moves whose playback is gone (a reset, their rig destroyed) stop
        TickLoadingPlatforms();
        FinishSecureOrders();
        UpdateTickEnabled();
        return;
    }
    TSet<uint64> Ended, Grounded; // entries that reached their end / were stopped by the ground this tick (WP-A1)
    const USCRigComponent* Traced = Doors.IsValidIndex(TraceDoor) ? Doors[TraceDoor].Rig.Get() : nullptr;
    TArray<FString> TraceLines; // sc.Doors.Trace: the traced door's clips advanced this tick
    TMap<int32, double> GroundStops;
    GangwayStops(DeltaSeconds, GroundStops);
    for (int32 I = Playback.Num() - 1; I >= 0; --I)
    {
        auto& P = Playback[I];
        if (P.bPaused) continue;
        const auto& C = ClipCatalog->Clips[P.Clip];
        const double Previous = P.Frame;
        const double* GroundStop = GroundStops.Find(P.OpeningGangway);
        const float PreviousSpeed = P.Speed;
        const bool bAtEnd = AdvanceClip(P, DeltaSeconds * C.Fps * FMath::Abs(P.Speed) * (GroundStop ? *GroundStop : 1.));
        if (P.Frame != Previous || P.Speed != PreviousSpeed) MarkDirty(P.Clip);
        const bool bEnded = GroundStop || bAtEnd;
        if (Traced && P.TargetRig.Get() == Traced)
            TraceLines.Add(FString::Printf(TEXT("clip=%s from=%.2f frame=%.2f last=%d speed=%.2f ended=%d"), *C.Id.ToString(), Previous, P.Frame, C.LastFrame, P.Speed, bEnded));
        if (bEnded)
        {
            // A move arrives at its clip's end; a gangway stopped by the ground short of it does not (WP-A1: the data does
            // not say the game plays the arrival then).
            (GroundStop ? Grounded : Ended).Add(P.Order);
            P.bPlaying = false;
            HeldPlayback.Add(P);
            Playback.RemoveAt(I);
        }
    }
    EvaluateClips();
    for (const FSCClipPlayback& P : HeldPlayback)
        if ((P.bPreview || P.bTransportEdited) && Ended.Contains(P.Order))
            ReconcileDoorStates(P.Clip, nullptr, P.Speed > 0, &P);
    UpdateDoorMotions(Ended, Grounded); // after the final pose: an arrival effect on a door bone starts where the bone ended
    TickLoadingPlatforms(); // the next door of a loading platform starts in the tick in which the one before arrives
    for (const auto& Pair : GroundStops) RememberGangwayStop(Pair.Key);
    for (const FString& Line : TraceLines)
    {
        const FSCDoorInteraction& D = Doors[TraceDoor];
        const FVector Tip = GetActorTransform().InverseTransformPosition(D.Rig->GetSocketTransform(D.Joint).TransformPosition(FVector(300)));
        UE_LOG(LogTemp, Display, TEXT("DOOR_TICK door=%d t=%.3f dt=%.4f open=%d %s tip=%.2f,%.2f,%.2f"), TraceDoor, GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0,
               DeltaSeconds, IsDoorOpen(TraceDoor), *Line, Tip.X, Tip.Y, Tip.Z);
    }
    FinishSecureOrders();
    if (!ScreenFaces.IsEmpty()) RefreshPanelScreens(); // WP-I1 I1-3: a door that started or stopped moving
    UpdateTickEnabled();
}
void ASCVehicle::BeginPlay()
{
    Super::BeginPlay();
    if (ActorHasTag(SCPlantWind::Tag))
    {
        FLinearColor Wind = SCPlantWind::Read(*GetWorld());
        Wind.A = SCPlantWind::Breeze;
        SCPlantWind::Set(*GetWorld(), Wind);
    }
    FSCLights::ResumeStyles(this);
    if (!CookedAudio.IsEmpty() && !bDeferCookedAudio) FSCAudioScene::LoadCooked(this); // WP-A1: a cooked level's audio
    if (!Lifts.IsEmpty()) UpdateTickEnabled(); // a prepared vehicle's lifts (RestoreLifts) tick with it
    // A prepared vehicle's drawn panels (WP-O1-4b-1c): their render targets' pixels are not saved, so they are drawn now,
    // whether or not anything else ticks the vehicle; the screen faces show their states.
    if (!FloorPanels.IsEmpty() || !DoorPanelLocks.IsEmpty()) RefreshFloorPanels();
    if (!ScreenFaces.IsEmpty()) RefreshPanelScreens();
}
void ASCVehicle::EndPlay(const EEndPlayReason::Type Reason)
{
    ReleaseLiftsOnTeardown(); // WP-N5b: no lift lease outlives its vehicle
    EndArbiterSession();      // review r9 #9: what it owes for its grant session is settled once
    if (USCAudioSubsystem* Audio = USCAudioSubsystem::Get(this)) Audio->RemoveScene(this);
    Super::EndPlay(Reason);
}
void ASCVehicle::Destroyed()
{
    // Review r9 #9: an actor destroyed without a BeginPlay (no EndPlay) settles too; once (EndPlay may have done it).
    ReleaseLiftsOnTeardown();
    EndArbiterSession();
    Super::Destroyed();
}
void ASCVehicle::EndArbiterSession()
{
    if (!ArbiterState) return;
    TArray<TFunction<void()>> Answers;
    SwapArbiterSession(ArbiterGeneration(), Answers, /*bEnd=*/true);
    ArbiterState.Reset();
    DeliverSettled(Answers);
}
void ASCVehicle::StartCookedAudio()
{
    if (!bDeferCookedAudio) return;
    bDeferCookedAudio = false;
    if (!CookedAudio.IsEmpty() && HasActorBegunPlay()) FSCAudioScene::LoadCooked(this);
}
void ASCVehicle::PreSave(FObjectPreSaveContext SaveContext)
{
    Super::PreSave(SaveContext);
    SaveLifts(); // WP-O1-4b-1b-2: the lifts as a prepared level keeps them
}
void ASCVehicle::PostLoad()
{
    Super::PostLoad();
    RestoreLifts(); // a prepared vehicle's lifts, from what its level saved
    // VIEW-4: its audio records are read and parsed on a worker while the level streams; BeginPlay registers them.
    if (!CookedAudio.IsEmpty() && FApp::IsGame()) FSCAudioScene::PreloadCooked(this);
}

void ASCVehicle::FireClipAudio(FSCClipPlayback& P, double Previous)
{
    USCAudioSubsystem* Audio = USCAudioSubsystem::Get(this);
    if (!ClipCatalog || !ClipCatalog->Clips.IsValidIndex(P.Clip)) return;
    const double Lo = FMath::Min(Previous, P.Frame), Hi = FMath::Max(Previous, P.Frame);
    if (Lo == Hi) return; // a zero-length step keeps the start frame for the first real advance
    const bool bFresh = P.bAudioFresh;
    P.bAudioFresh = false;
    const int8 Dir = P.Speed >= 0 ? 1 : -1;
    const double Last = ClipCatalog->Clips[P.Clip].LastFrame;
    for (const FSCClipBinding& B : ClipCatalog->Clips[P.Clip].Bindings)
    {
        if (B.AudioEvents.IsEmpty()) continue;
        for (USCRigComponent* Rig : Rigs)
        {
            if (!Rig || Rig->GetSkeletalMeshAsset() != B.Mesh || !AppliesTo(P, Rig)) continue;
            int8 Shown = -1; // whether this entry shows on Rig at all (a later layer may cover every channel it drives there)
            for (const FSCClipAudioEvent& E : B.AudioEvents)
            {
                if (E.Direction != 0 && E.Direction != Dir) continue;
                // The event's clip frame in this direction (reverse playback aligns a source with the clip's end).
                const double F = Dir < 0 && E.FrameReverse >= 0 ? E.FrameReverse : E.Frame;
                // Crossed this frame: (Lo, Hi] forward, [Lo, Hi) backward. On the first advance, an event the authors put at the
                // start of play in this direction (within one clip frame of it: the C2 doors' audio_trigger at t 0.0001 and
                // audio_trigger_reverse at t 0.9999) is the motion's start sound: it plays also when the clip starts past it (a
                // door turned around mid-stroke starts its other clip or direction at the frame showing its pose).
                const bool bStartSound = bFresh && (Dir > 0 ? F <= Lo && F <= 1.0 : F >= Hi && F >= Last - 1.0);
                const bool bCrossed = bStartSound || (Dir > 0 ? F > Lo && F <= Hi : F < Hi && F >= Lo);
                if (!bCrossed) continue;
                if (Shown < 0) Shown = IsCoveredOnRig(P, Rig) ? 0 : 1;
                if (!Shown) continue;
                ++ClipAudioEvents;
                LastClipAudioTrigger = E.Trigger;
                if (TraceDoor != INDEX_NONE && Doors.IsValidIndex(TraceDoor) && Doors[TraceDoor].Rig == Rig)
                    UE_LOG(LogTemp, Display, TEXT("DOOR_AUDIO_EVENT door=%d clip=%s trigger=%s event_frame=%.2f from=%.2f to=%.2f speed=%.2f"), TraceDoor,
                           *ClipCatalog->Clips[P.Clip].Id.ToString(), *E.Trigger, F, Previous, P.Frame, P.Speed);
                if (Audio) Audio->PlayClipEvent(this, Rig, E.Trigger, E.Bone, E.Offset);
            }
        }
    }
}

void ASCVehicle::StartFragmentSounds(const FSCClipFragment& Option, TConstArrayView<int32> Clips, USCRigComponent* Target, float SpeedScale, double Skipped)
{
    USCAudioSubsystem* Audio = USCAudioSubsystem::Get(this);
    // The game ends a sound with its procedural clip: when the next one of its layer starts (Left) or another fragment takes
    // the scope. (One whose fragment is over rings out: nothing took its place.)
    auto Replaced = [&](bool bTargeted, const USCRigComponent* Rig, const TArray<FName>& Scopes,
                        const TArray<FName>& Contexts, const FString& FragmentOwner, TConstArrayView<int32> PreviousClips) {
        if (bTargeted && !Rig) return true;
        // A targeted and a whole-vehicle order meet where the latter addresses that rig.
        const bool bMeet = bTargeted && Target ? Rig == Target :
            bTargeted ? PlaysFragmentOn(Clips, Option.Contexts, Option.Owner, Rig) :
            !Target || PlaysFragmentOn(PreviousClips, Contexts, FragmentOwner, Target);
        return bMeet && Conflicts(Option.Scopes, Scopes);
    };
    SoundOnlyOrders.RemoveAll([&](const FSoundOnlyOrder& Order) {
        return Replaced(Order.bTargeted, Order.Target.Rig.Get(), Order.Scopes, Order.Contexts, Order.Owner, {});
    });
    for (int32 I = FragmentSounds.Num() - 1; I >= 0; --I)
    {
        const FSCFragmentSoundPlay& P = FragmentSounds[I];
        if (!Replaced(P.bTargeted, P.TargetRig.Get(), P.Scopes, P.Contexts, P.Owner, P.Clips)) continue;
        if (Audio) Audio->Stop(P.Post, 0.05f); // none for a sound that still waits
        FragmentSounds.RemoveAt(I);
    }
    if (SpeedScale > 0)
        for (const FSCFragmentSound& Sound : Option.Sounds)
        {
            const double Wait = Sound.Time / SpeedScale - Skipped, End = Sound.End / SpeedScale - Skipped;
            const bool bEnds = Sound.End >= 0;
            if ((Wait < 0 && Sound.Time > 0) || (bEnds && End <= 0)) continue;
            FSCFragmentSoundPlay& P = FragmentSounds.AddDefaulted_GetRef();
            P.Sound = Sound;
            P.Option = Option.OptionId.IsEmpty() ? Option.Json : Option.OptionId;
            P.Clips = Clips;
            P.Owner = Option.Owner;
            P.Scopes = Option.Scopes;
            P.Contexts = Option.Contexts;
            P.TargetRig = Target;
            P.bTargeted = Target != nullptr;
            P.Wait = FMath::Max(Wait, 0.);
            if (bEnds) P.Left = End - P.Wait;
        }
    UpdateTickEnabled();
}
bool ASCVehicle::PlaysFragmentOn(TConstArrayView<int32> Clips, const TArray<FName>& Contexts, const FString& FragmentOwner, const USCRigComponent* Rig) const
{
    if (!Rig || !ClipCatalog || !PlaysOn(Contexts, Rig)) return false;
    if (Clips.IsEmpty())
    {
        if (!FragmentOwner.IsEmpty()) return FSCImportedClip::SameOwner(FragmentOwner, Rig->OwnerEntity);
        return !Rig->ScopeContext.IsNone() || FSCImportedClip::SameOwner(Manifest.Root.EntityName, Rig->OwnerEntity);
    }
    return Algo::AnyOf(Clips, [&](int32 Clip) {
        return ClipCatalog->Clips.IsValidIndex(Clip) && ClipCatalog->Clips[Clip].BindingFor(Rig);
    });
}
USCRigComponent* ASCVehicle::FragmentSoundRig(const FSCFragmentSoundPlay& P) const
{
    // At the joint of a rig that the option poses, else of one of the vehicle's own (the legs' part names the hull's joints on
    // some ships).
    USCRigComponent *Posed = P.TargetRig.Get(), *Root = nullptr;
    const FName Joint = P.Sound.Joint;
    auto Has = [&](const USCRigComponent* Rig) { return Rig && !Joint.IsNone() && Rig->GetBoneIndex(Joint) != INDEX_NONE; };
    if (Has(Posed)) return Posed;
    for (USCRigComponent* Rig : Rigs)
        if (!P.bTargeted && Has(Rig) && PlaysFragmentOn(P.Clips, P.Contexts, P.Owner, Rig)) return Rig;
    for (USCRigComponent* Rig : Rigs)
        if (Has(Rig) && Rig->ScopeContext.IsNone() &&
            (!P.Clips.IsEmpty() || FSCImportedClip::SameOwner(Manifest.Root.EntityName, Rig->OwnerEntity))) return Rig;
    // No such joint: at the item that the option poses, a seat for example. A landing gear leg is a part of the vehicle.
    for (USCRigComponent* Rig : Rigs)
    {
        if (!Rig) continue;
        if (!Posed && (Rig->ScopeContext.IsNone() || !P.Owner.IsEmpty()) && PlaysFragmentOn(P.Clips, P.Contexts, P.Owner, Rig))
            Posed = Rig;
        if (!Root && ClipCatalog && ClipCatalog->RootMesh && Rig->GetSkeletalMeshAsset() == ClipCatalog->RootMesh) Root = Rig;
    }
    return Posed ? Posed : Root;
}
void ASCVehicle::TickFragmentSounds(double DeltaSeconds)
{
    USCAudioSubsystem* Audio = USCAudioSubsystem::Get(this);
    for (FSCFragmentSoundPlay& P : FragmentSounds)
    {
        double Played = DeltaSeconds;
        if (!P.bPosted)
        {
            if ((P.Wait -= DeltaSeconds) > 0) continue;
            Played = -P.Wait;
            P.bPosted = true;
            P.Wait = 0;
            P.Rig = P.bTargeted && !P.TargetRig.IsValid() ? nullptr : FragmentSoundRig(P);
            if (Audio && (P.Rig.IsValid() || (P.Clips.IsEmpty() && !P.bTargeted)))
                P.Post = Audio->PlayClipEvent(this, P.Rig.Get(), P.Sound.Trigger, P.Sound.Joint.IsNone() ? FString() : P.Sound.Joint.ToString(), FVector::ZeroVector);
        }
        if (P.Left < 0 || (P.Left -= Played) > 0) continue;
        P.Left = -1;
        if (Audio) Audio->Stop(P.Post, 0.05f);
        P.Post = INDEX_NONE;
    }
}

void ASCVehicle::BeginAssembly()
{
    bAssembling = true;
    SetHidden(true);
    UpdateTickEnabled();
}
void ASCVehicle::EndAssembly(bool bAtOnce)
{
    if (!bAssembling) return;
    bAssembling = false;
    SetHidden(false); // the flag only: each component's proxy follows when it is marked
    TArray<UActorComponent*> Decals;
    TArray<UActorComponent*> Lamps;
    for (UActorComponent* C : GetComponents())
    {
        const USceneComponent* Scene = Cast<USceneComponent>(C);
        if (!Scene || !Scene->IsRegistered() || !Scene->GetVisibleFlag() || Scene->bHiddenInGame) continue; // looks the same with the actor shown
        if (Scene->IsA<ULightComponentBase>()) Lamps.Add(C); // last: no light through a wall that is not there yet
        else if (Scene->IsA<UDecalComponent>()) Decals.Add(C); // the proxy also captures the actor's hidden flag
        else if (Scene->IsA<UPrimitiveComponent>()) Unseen.Add(C);
    }
    Unseen.Append(Decals);
    Unseen.Append(Lamps);
    UnseenLamps = Lamps.Num();
    AppearCount = 100;
    LastAppear = 0;
    if (bAtOnce) Appear(Unseen.Num());
    else if (Unseen.Num() > UnseenLamps) HideFromPlayers(true);
    UpdateTickEnabled();
}
void ASCVehicle::Appear(int32 Count)
{
    const bool bParts = Unseen.Num() > UnseenLamps;
    Count = FMath::Min(Count, Unseen.Num());
    for (int32 I = 0; I < Count; ++I)
        if (UActorComponent* C = Unseen[I].Get()) C->MarkRenderStateDirty();
    Unseen.RemoveAt(0, Count);
    if (bParts && Unseen.Num() <= UnseenLamps) HideFromPlayers(false); // this frame draws the last of them
}
void ASCVehicle::HideFromPlayers(bool bHide)
{
    for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        if (APlayerController* Player = It->Get())
        {
            if (bHide) Player->HiddenActors.AddUnique(this);
            else Player->HiddenActors.Remove(this);
        }
}
void ASCVehicle::UpdateTickEnabled()
{
    if (bAssembling)
    {
        SetActorTickEnabled(false);
        return;
    }
    SetTickableWhenPaused(!Unseen.IsEmpty()); // a ship loaded in a paused world is shown too
    bool bLifts = false;
    for (const TSharedPtr<FSCLift>& Lift : Lifts) bLifts |= Lift->NeedsTick();
    const FArbiterSession* S = Grants();
    const bool bSessionWork = S && (!S->Relocks.IsEmpty() || !S->Secure.IsEmpty() || !S->LiftGrants.IsEmpty());
    SetActorTickEnabled(bSessionWork || Playback.ContainsByPredicate([](const FSCClipPlayback& P) { return !P.bPaused; }) || bLifts ||
                        !LoopingLights.IsEmpty() || !DoorMotions.IsEmpty() || !Unseen.IsEmpty() ||
                        FragmentSounds.ContainsByPredicate([](const FSCFragmentSoundPlay& P) { return !P.bPosted || P.Left >= 0; }));
}
void ASCVehicle::EvaluateClips()
{
    if (DirtyMeshes.IsEmpty()) return;
    TArray<FSCClipPlayback> ClipLayers = HeldPlayback;
    ClipLayers.Append(Playback);
    ClipLayers.Sort([](const FSCClipPlayback& A, const FSCClipPlayback& B) { return A.Order < B.Order; });
    // Only affected rigs are rebuilt. Held layers preserve the last authored pose and overlap order.
    for (USCRigComponent* Rig : Rigs)
    {
        if (!Rig) continue;
        if (!DirtyMeshes.Contains(Rig->GetSkeletalMeshAsset())) continue;
        const auto& Bind = Rig->GetSkeletalMeshAsset()->GetRefSkeleton().GetRefBonePose();
        TArray<FTransform> Pose = Bind;
        // Gameplay layers normally compose individual channels. A preview layer claims the whole bone for arbitration.
        TMap<int32, uint64> PreviewBones;
        for (const auto& P : ClipLayers)
            if (P.bPreview && AppliesTo(P, Rig))
                for (const auto& B : ClipCatalog->Clips[P.Clip].Bindings)
                    if (B.Mesh == Rig->GetSkeletalMeshAsset())
                        for (const auto& T : B.Tracks)
                            if (T.bRotation || T.bPosition) PreviewBones.Add(T.Bone, 0);
        for (const auto& P : ClipLayers)
            for (const auto& B : ClipCatalog->Clips[P.Clip].Bindings)
                if (AppliesTo(P, Rig) && B.Mesh == Rig->GetSkeletalMeshAsset())
                    for (const auto& T : B.Tracks)
                    {
                        if (!Pose.IsValidIndex(T.Bone) || (!T.bRotation && !T.bPosition)) continue;
                        if (uint64* Previous = PreviewBones.Find(T.Bone); Previous && *Previous != P.Order)
                        {
                            Pose[T.Bone] = Bind[T.Bone];
                            *Previous = P.Order;
                        }
                        const FTransform Sample =
                            FSCClipSampling::Sample(T, FSCClipSampling::TrackFrame(ClipCatalog->Clips[P.Clip], T, P.Frame, P.Speed < 0));
                        if (T.bRotation) Pose[T.Bone].SetRotation(Sample.GetRotation());
                        if (T.bPosition) Pose[T.Bone].SetTranslation(Sample.GetTranslation());
                    }
        // Clip layers supply the rig pose. The seat controller owns its authored pedal channels.
        Rig->ApplySeatControlPose(Pose);
        bool Changed = Pose.Num() != Rig->LocalPose.Num();
        for (int32 I = 0; !Changed && I < Pose.Num(); ++I)
            Changed |= !Pose[I].Equals(Rig->LocalPose[I], 1.e-8);
        if (!Changed) continue;
        Rig->LocalPose = MoveTemp(Pose);
        Rig->RefreshBoneTransforms();
        ++PoseEvaluations;
    }
    DirtyMeshes.Reset();
}

void ASCVehicle::RefreshLightShadowPolicy()
{
    FSCLights::RefreshShadows(this);
}

bool ASCVehicle::IsInsideLightArea(const FVector& World) const
{
    for (const FSCLightArea& Area : LightAreas)
        if (Area.Contains(World)) return true;
    return false;
}
FString ASCVehicle::LightRoomAt(const FVector& World) const
{
    for (const FSCLightArea& Area : LightAreas)
        if (FString Room = Area.RoomAt(World); !Room.IsEmpty()) return Room;
    return FString();
}
int32 ASCVehicle::LightChannelAt(const FVector& World) const
{
    const FString Room = LightRoomAt(World);
    if (Room.IsEmpty()) return 0;
    const int32* Channel = LightRoomChannels.Find(Room);
    return Channel ? *Channel : 1; // before FSCLightAreas::Apply: the WP-U3b inside channel
}
namespace
{
/** Point P inside a volume, all in the volume's frame. ShapeEnds: per shape, end (exclusive) in Triangles; empty: one shape. */
bool IsInVolume(const TArray<FVector>& Triangles, const TArray<int32>& ShapeEnds, const FBox& Bounds, const FVector& P)
{
    if (Triangles.Num() < 3 || !Bounds.IsInside(P)) return false;
    // Parity of crossings along a ray off every axis and diagonal (no grazing of axis-aligned edges); the ray ends
    // past the bounds, so every crossing is counted. Each shape is its own closed volume (overlapping shapes: inside
    // any), and hits at the same distance are one crossing (a ray through an edge shared by two triangles).
    const FVector End = P + FVector(1, 0.0013, 0.0007).GetSafeNormal() * (Bounds.GetSize().Size() * 2 + 100);
    int32 Begin = 0;
    TArray<double> Hits;
    for (const int32 ShapeEnd : ShapeEnds.IsEmpty() ? TArray<int32>{Triangles.Num()} : ShapeEnds)
    {
        Hits.Reset();
        for (int32 T = Begin; T + 2 < FMath::Min(ShapeEnd, Triangles.Num()); T += 3)
        {
            FVector Hit, Normal;
            if (FMath::SegmentTriangleIntersection(P, End, Triangles[T], Triangles[T + 1], Triangles[T + 2], Hit, Normal))
                Hits.Add(FVector::Dist(P, Hit));
        }
        Begin = ShapeEnd;
        Hits.Sort();
        int32 Crossings = 0;
        for (int32 H = 0; H < Hits.Num(); ++H)
            if (H == 0 || Hits[H] - Hits[H - 1] > 1e-3) ++Crossings; // 10 um apart: the same surface point
        if (Crossings % 2 == 1) return true;
    }
    return false;
}
/** Segment A-B crossing the volume's surface, all in the volume's frame. */
bool CrossesVolume(const TArray<FVector>& Triangles, const FBox& Bounds, const FVector& A, const FVector& B)
{
    if (Triangles.Num() < 3 || !Bounds.Intersect(FBox(FVector::Min(A, B), FVector::Max(A, B)))) return false;
    for (int32 T = 0; T + 2 < Triangles.Num(); T += 3)
    {
        FVector Hit, Normal;
        if (FMath::SegmentTriangleIntersection(A, B, Triangles[T], Triangles[T + 1], Triangles[T + 2], Hit, Normal)) return true;
    }
    return false;
}
/** Where a part's volume stands now. False when that cannot be told: the part is gone, its joint has no pose, or it is scaled to nothing. */
bool VolumeFrame(const FSCGridVolume& Volume, FTransform& Out)
{
    const USceneComponent* Part = Volume.Part;
    if (!IsValid(Part)) return false;
    if (!Volume.Joint.IsNone())
    {
        const auto* Skinned = Cast<USkinnedMeshComponent>(Part);
        if (!Skinned || !Skinned->GetComponentSpaceTransforms().IsValidIndex(Skinned->GetBoneIndex(Volume.Joint))) return false;
    }
    Out = Part->GetSocketTransform(Volume.Joint);
    return Out.GetScale3D().GetAbsMin() > UE_KINDA_SMALL_NUMBER;
}
}
bool ASCVehicle::IsInPhysicsGrid(const FVector& World) const
{
    if (IsInVolume(PhysicsGridTriangles, PhysicsGridShapeEnds, PhysicsGridBounds, GetActorTransform().InverseTransformPosition(World))) return true;
    FTransform Part;
    for (const FSCGridVolume& Volume : GridVolumes)
        if (VolumeFrame(Volume, Part) && IsInVolume(Volume.Triangles, {}, Volume.Bounds, Part.InverseTransformPosition(World))) return true;
    return false;
}
bool ASCVehicle::IsInPhysicsGrid(const FVector& Bottom, const FVector& Top) const
{
    if (IsInPhysicsGrid(Bottom)) return true;
    const FTransform& Actor = GetActorTransform();
    if (CrossesVolume(PhysicsGridTriangles, PhysicsGridBounds, Actor.InverseTransformPosition(Bottom), Actor.InverseTransformPosition(Top))) return true;
    FTransform Part;
    for (const FSCGridVolume& Volume : GridVolumes)
        if (VolumeFrame(Volume, Part) && CrossesVolume(Volume.Triangles, Volume.Bounds, Part.InverseTransformPosition(Bottom), Part.InverseTransformPosition(Top)))
            return true;
    return false;
}

double ASCVehicle::LowestVisibleZ(FString* OutPart) const
{
    // The true lowest surface of the parts, the lowest box first: a rig's CPU-skinned collision (current pose), else the
    // part's own collision triangles; bounds only for parts without collision. A box holds its part, so the search ends at
    // the first box that starts above the surface found. How far a box reaches below its part does not matter (a rig's is
    // its mesh's box moved by every bone, those that carry none of its skin included): it only costs a look at the part.
    TArray<const UPrimitiveComponent*> Parts;
    ForEachComponent<UPrimitiveComponent>(false, [&](const UPrimitiveComponent* C) {
        if (!C->IsRegistered() || !C->IsVisible() || C->bHiddenInGame || C->ComponentHasTag(TEXT("SCGameCollision"))) return;
        // Only solid surfaces bear weight: parts the importer drew without shadows (glass, glow, decals, light beams) and
        // parts drawn entirely with translucent materials are skipped.
        if (!C->CastShadow) return;
        // A rig that only carries a skeleton has no surface: what hangs on its bones is a part itself. Its bounds are its
        // mesh's empty box at the origin moved by every bone, which a gear bone turned about a hinge far from the origin
        // throws tens of metres below the ship.
        if (const auto* Rig = Cast<USCRigComponent>(C); Rig && !Rig->HasRenderGeometry()) return;
        if (const auto* SM = Cast<UStaticMeshComponent>(C); SM && SM->GetStaticMesh() && SM->GetStaticMesh()->GetRenderData() &&
                                                            !SM->GetStaticMesh()->GetRenderData()->LODResources.IsEmpty())
        {
            bool bSolid = false;
            for (const FStaticMeshSection& Section : SM->GetStaticMesh()->GetRenderData()->LODResources[0].Sections)
                if (const UMaterialInterface* M = SM->GetMaterial(Section.MaterialIndex); M && !IsTranslucentBlendMode(*M))
                    bSolid = true;
            if (!bSolid) return;
        }
        Parts.Add(C);
    });
    Parts.Sort([](const UPrimitiveComponent& A, const UPrimitiveComponent& B) { return A.Bounds.GetBox().Min.Z < B.Bounds.GetBox().Min.Z; });
    double Lowest = TNumericLimits<double>::Max();
    auto TakeAt = [&](const FVector& P, const UPrimitiveComponent* C) {
        if (P.Z >= Lowest) return;
        Lowest = P.Z;
        if (OutPart)
            *OutPart = FString::Printf(TEXT("%s at %s socket=%s"), C->ComponentTags.Num() ? *C->ComponentTags[0].ToString() : *C->GetName(),
                                       *P.ToCompactString(), *C->GetAttachSocketName().ToString());
    };
    auto Take = [&](double Z, const UPrimitiveComponent* C) { TakeAt(FVector(C->Bounds.Origin.X, C->Bounds.Origin.Y, Z), C); };
    TArray<FVector3f> Skinned;
    for (const UPrimitiveComponent* C : Parts)
    {
        const FBox Box = C->Bounds.GetBox();
        if (Box.Min.Z >= Lowest) break;
        if (const auto* Rig = Cast<USCRigComponent>(C); Rig && Rig->ReadCollisionVertices(Skinned) && !Skinned.IsEmpty())
        {
            const FTransform& World = Rig->GetComponentTransform();
            for (const FVector3f& V : Skinned) TakeAt(World.TransformPosition(FVector(V)), C);
            continue;
        }
        // The part's collision triangles (local space) placed by its current transform: exact, and independent of when the
        // physics scene catches up with a pose snapped this frame.
        bool bVertices = false;
        if (UBodySetup* Body = const_cast<UPrimitiveComponent*>(C)->GetBodySetup())
        {
            // An instanced part (repeated rigid parts consolidated at prep): its mesh at every instance.
            TArray<FTransform, TInlineAllocator<1>> Placements;
            if (const auto* Instanced = Cast<UInstancedStaticMeshComponent>(C))
            {
                for (int32 Index = 0; Index < Instanced->GetInstanceCount(); ++Index)
                    if (FTransform T; Instanced->GetInstanceTransform(Index, T, /*bWorldSpace*/ true)) Placements.Add(T);
            }
            else
                Placements.Add(C->GetComponentTransform());
            for (const FTransform& World : Placements)
                for (const Chaos::FTriangleMeshImplicitObjectPtr& Mesh : Body->TriMeshGeometries)
                {
                    if (!Mesh) continue;
                    const auto& Particles = Mesh->Particles();
                    for (uint32 I = 0; I < Particles.Size(); ++I) TakeAt(World.TransformPosition(FVector(Particles.GetX(I))), C);
                    bVertices |= Particles.Size() > 0;
                }
        }
        if (!bVertices) Take(Box.Min.Z, C);
    }
    return Lowest;
}
int32 ASCVehicle::RestOnLandingGear()
{
    if (!ClipCatalog) return 0;
    int32 Posed = 0;
    for (int32 Index = 0; Index < ClipCatalog->Clips.Num(); ++Index)
    {
        const FSCImportedClip& C = ClipCatalog->Clips[Index];
        if (!C.Bindings.IsEmpty() && C.Fragments.ContainsByPredicate([](const auto& F) {
                return F.Fragment == FName(TEXT("Landing_Gear")) && F.FragmentTags.Contains(FName(TEXT("Compress")));
            }))
            Posed += StartClip(Index, 1, true, true) ? 1 : 0;
    }
    return Posed;
}
