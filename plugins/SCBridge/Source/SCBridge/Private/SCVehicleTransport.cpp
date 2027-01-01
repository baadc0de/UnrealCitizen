// Frame transport for the vehicle's ordered clip layers.
#include "SCVehicle.h"
#include "Engine/SkeletalMesh.h"
#include "SCAudioSystem.h"
#include "SCRigComponent.h"

bool FSCImportedClip::SameOwner(const FString& A, const FString& B)
{
    auto ArchivePath = [](FString Path) {
        Path.ReplaceInline(TEXT("\\"), TEXT("/"));
        Path.RemoveFromStart(TEXT("Data/"), ESearchCase::IgnoreCase);
        return Path;
    };
    return A.Equals(B, ESearchCase::IgnoreCase) || ArchivePath(A).Equals(ArchivePath(B), ESearchCase::IgnoreCase);
}

bool FSCImportedClip::ContainsOwner(const TArray<FString>& Owners, const USCRigComponent* Rig)
{
    return Rig && Owners.ContainsByPredicate([Rig](const FString& Owner) { return SameOwner(Owner, Rig->OwnerEntity); });
}

bool FSCImportedClip::IsFor(const USCRigComponent* Rig) const
{
    return Rig && IsFor(Rig->OwnerEntity, Rig->LoadoutPort);
}

bool FSCImportedClip::IsFor(const FString& PartOwner, const FString& PartPort) const
{
    if (!ReceiverPorts.IsEmpty()) return ReceiverPorts.Contains(PartPort);
    return Items.IsEmpty() || Items.ContainsByPredicate([&](const FString& Item) { return SameOwner(Item, PartOwner); });
}

const FSCClipBinding* FSCImportedClip::BindingFor(const USCRigComponent* Rig) const
{
    if (!IsFor(Rig)) return nullptr;
    const USkeletalMesh* Mesh = Rig->GetSkeletalMeshAsset();
    return Mesh ? Bindings.FindByPredicate([Mesh](const FSCClipBinding& B) { return B.Mesh == Mesh; }) : nullptr;
}

namespace
{
bool ValidRate(ESCClipLoop Loop, float Speed)
{
    return Loop <= ESCClipLoop::PingPong && FMath::IsFinite(Speed) && Speed >= .25f && Speed <= 2.f;
}
}

const FSCClipPlayback* ASCVehicle::FindClipPlayback(int32 Index) const
{
    for (const TArray<FSCClipPlayback>* List : {&Playback, &HeldPlayback})
    {
        const FSCClipPlayback* Latest = nullptr;
        for (const FSCClipPlayback& P : *List)
            if (P.Clip == Index && (!P.bTargeted || P.TargetRig.IsValid()) && (!Latest || P.Order > Latest->Order))
                Latest = &P;
        if (Latest) return Latest;
    }
    return nullptr;
}

bool ASCVehicle::StartPreviewLayer(int32 Index, ESCClipLoop Loop, float Speed, int32 PausedFrame)
{
    if (!ValidRate(Loop, Speed) || !ClipCatalog || !ClipCatalog->Clips.IsValidIndex(Index)) return false;
    const FSCImportedClip& Clip = ClipCatalog->Clips[Index];
    FSCClipPlayback Layer;
    Layer.bPreview = true;
    Layer.Loop = Loop;
    Layer.bPaused = PausedFrame != INDEX_NONE && Clip.LastFrame > 0;
    Layer.bScrubbed = Layer.bPaused;
    Layer.bAudioFresh = PausedFrame == INDEX_NONE;

    if (!StartClip(Index, Speed, false, false, {}, nullptr, PausedFrame, {}, &Layer)) return false;
    FSCClipPlayback& Started = Clip.LastFrame > 0 ? Playback.Last() : HeldPlayback.Last();
    if (PausedFrame != INDEX_NONE)
    {
        SilenceEditedLayer(Started);
        UpdateTickEnabled();
    }
    ReconcilePreviewDoorPose(Started, PausedFrame != INDEX_NONE);
    return true;
}

bool ASCVehicle::PlayPreviewClip(int32 Index, ESCClipLoop Loop, float Speed)
{
    return StartPreviewLayer(Index, Loop, Speed);
}

void ASCVehicle::ReconcilePreviewDoorPose(const FSCClipPlayback& Layer, bool bInterruptOpening)
{
    const int32 Last = ClipCatalog->Clips[Layer.Clip].LastFrame;
    const bool bHeld = !Layer.bPlaying || Layer.bPaused;
    const bool bAtLast = Layer.Frame == Last;
    ReconcileDoorStates(Layer.Clip, nullptr, bHeld ? bAtLast : Layer.Speed > 0, &Layer,
                        bHeld && (Layer.Frame == 0 || bAtLast), bInterruptOpening);
}

void ASCVehicle::SilenceEditedLayer(FSCClipPlayback& Layer)
{
    Layer.bAudioFresh = false;
    USCAudioSubsystem* Audio = USCAudioSubsystem::Get(this);
    FragmentSounds.RemoveAll([&](const FSCFragmentSoundPlay& Sound) {
        if (!Sound.Clips.Contains(Layer.Clip)) return false;
        if (!Layer.Scopes.IsEmpty() && !Sound.Scopes.IsEmpty() &&
            !Layer.Scopes.ContainsByPredicate([&](FName Scope) { return Sound.Scopes.Contains(Scope); })) return false;
        if (Sound.bTargeted && !AppliesTo(Layer, Sound.TargetRig.Get())) return false;
        if (Layer.bTargeted && !PlaysOn(Sound.Contexts, Layer.TargetRig.Get())) return false;
        if (Audio) Audio->Stop(Sound.Post, .05f);
        return true;
    });
}

bool ASCVehicle::PausePreviewClip(int32 Index, bool bPause)
{
    if (!ClipCatalog || !ClipCatalog->Clips.IsValidIndex(Index)) return false;
    bool bFound = false;
    for (FSCClipPlayback& P : Playback)
        if (P.Clip == Index && (!P.bTargeted || P.TargetRig.IsValid()))
        {
            bFound = true;
            if (P.bPaused == bPause) continue;
            P.bPaused = bPause;
            if (!bPause) P.bScrubbed = false;
            if (bPause)
            {
                SilenceEditedLayer(P);
                P.bTransportEdited = true;
            }
            ReconcilePreviewDoorPose(P);
        }
    UpdateTickEnabled();
    return bFound;
}

bool ASCVehicle::SeekPreviewClip(int32 Index, int32 Frame, ESCClipLoop Loop, float Speed)
{
    if (!ClipCatalog || !ClipCatalog->Clips.IsValidIndex(Index)) return false;
    const FSCImportedClip& Clip = ClipCatalog->Clips[Index];
    Frame = FMath::Clamp(Frame, 0, Clip.LastFrame);
    const FSCClipPlayback* Previous = FindClipPlayback(Index);
    if (!Previous || !Previous->bPlaying) return StartPreviewLayer(Index, Loop, Speed, Frame);

    TArray<FSCClipPlayback*> Posed;
    uint64 LatestOther = 0;
    for (FSCClipPlayback& P : Playback)
    {
        if (P.Clip == Index && (!P.bTargeted || P.TargetRig.IsValid()))
            Posed.Add(&P);
        else
            LatestOther = FMath::Max(LatestOther, P.Order);
    }
    for (const FSCClipPlayback& P : HeldPlayback)
        LatestOther = FMath::Max(LatestOther, P.Order);

    // Posing a live clip takes priority and keeps its receivers in their existing order.
    Posed.Sort([](const FSCClipPlayback& A, const FSCClipPlayback& B) { return A.Order < B.Order; });
    const bool bRaise = Posed[0]->Order < LatestOther;
    for (FSCClipPlayback* P : Posed)
    {
        if (bRaise) P->Order = ++NextOrder;
        P->bPaused = true;
        P->bScrubbed = true;
        P->bTransportEdited = true;
        P->Frame = Frame;
        if (P->bReturnLeg)
        {
            P->Speed = -P->Speed;
            P->bReturnLeg = false;
        }
        SilenceEditedLayer(*P);
    }
    MarkDirty(Index);
    EvaluateClips();
    for (const FSCClipPlayback* P : Posed)
        ReconcilePreviewDoorPose(*P, true);
    UpdateTickEnabled();
    return true;
}

bool ASCVehicle::StepPreviewClip(int32 Index, int32 Direction, ESCClipLoop Loop, float Speed)
{
    if (Direction != -1 && Direction != 1) return false;
    const FSCClipPlayback* P = FindClipPlayback(Index);
    const double Frame = P ? P->Frame : 0.;
    // Step to the next integer in the requested direction, even between keys.
    const double Next = Direction > 0 ? FMath::FloorToDouble(Frame) + 1 : FMath::CeilToDouble(Frame) - 1;
    if (!ClipCatalog || !ClipCatalog->Clips.IsValidIndex(Index)) return false;
    return SeekPreviewClip(Index, int32(FMath::Clamp(Next, 0., double(ClipCatalog->Clips[Index].LastFrame))), Loop, Speed);
}

bool ASCVehicle::StopPreviewClip(int32 Index)
{
    if (!ClipCatalog || !ClipCatalog->Clips.IsValidIndex(Index)) return false;
    bool bFound = false;
    for (int32 I = Playback.Num() - 1; I >= 0; --I)
    {
        FSCClipPlayback& P = Playback[I];
        if (P.Clip != Index) continue;
        SilenceEditedLayer(P);
        P.bPlaying = P.bPaused = false;
        ReconcilePreviewDoorPose(P, true);
        HeldPlayback.Add(MoveTemp(P));
        Playback.RemoveAt(I);
        bFound = true;
    }
    UpdateTickEnabled();
    return bFound;
}

bool ASCVehicle::SetPreviewClipRate(int32 Index, ESCClipLoop Loop, float Speed)
{
    if (!ValidRate(Loop, Speed) || !ClipCatalog || !ClipCatalog->Clips.IsValidIndex(Index)) return false;
    bool bFound = false;
    for (FSCClipPlayback& P : Playback)
        if (P.Clip == Index && (!P.bTargeted || P.TargetRig.IsValid()))
        {
            bFound = true;
            const bool bRestoreDirection = P.bReturnLeg && Loop != ESCClipLoop::PingPong;
            const float Direction = bRestoreDirection ? -P.Speed : P.Speed;
            const float SignedSpeed = Direction < 0 ? -Speed : Speed;
            if (P.Speed == SignedSpeed && P.Loop == Loop) continue;
            const bool bModeChanged = P.Loop != Loop;
            SilenceEditedLayer(P);
            P.Speed = SignedSpeed;
            P.Loop = Loop;
            if (bRestoreDirection)
            {
                P.bReturnLeg = false;
                MarkDirty(Index); // shorter tracks use the clip's direction to choose their keys
            }
            if (Loop != ESCClipLoop::Once)
            {
                P.OpeningGangway = INDEX_NONE;
                P.bTransportEdited = true;
            }
            if (bModeChanged) ReconcilePreviewDoorPose(P);
        }
    EvaluateClips();
    UpdateTickEnabled();
    return bFound;
}

bool ASCVehicle::AdvanceClip(FSCClipPlayback& P, double Frames)
{
    const double Last = ClipCatalog->Clips[P.Clip].LastFrame;
    auto Advance = [&](double To) {
        const double Previous = P.Frame;
        P.Frame = To;
        FireClipAudio(P, Previous);
    };
    if (P.Loop == ESCClipLoop::Once || Last <= 0)
    {
        const double End = P.Speed > 0 ? Last : 0.;
        Advance(FMath::Clamp(P.Frame + (P.Speed > 0 ? Frames : -Frames), 0., Last));
        return P.Frame == End;
    }

    // A long hitch keeps the final playhead but posts at most one full period of cues plus the remainder.
    const double Period = P.Loop == ESCClipLoop::Loop ? Last : 2 * Last;
    if (Frames > Period) Frames = Period + FMath::Fmod(Frames, Period);
    while (Frames > 0.)
    {
        const double End = P.Speed > 0 ? Last : 0.;
        const double Distance = FMath::Abs(End - P.Frame);
        if (Frames <= Distance)
        {
            Advance(Frames == Distance ? End : P.Frame + (P.Speed > 0 ? Frames : -Frames));
            break;
        }
        Advance(End);
        Frames -= Distance;
        if (P.Loop == ESCClipLoop::PingPong)
        {
            P.Speed = -P.Speed;
            P.bReturnLeg = !P.bReturnLeg;
        }
        else P.Frame = P.Speed > 0 ? 0. : Last;
        P.bAudioFresh = true;
    }
    return false;
}

void ASCVehicle::GetClipConflicts(TSet<int32>& Out) const
{
    Out.Reset();
    if (!ClipCatalog || Playback.Num() + HeldPlayback.Num() < 2) return;
    TMap<int32, int32> FirstClip;
    for (const USCRigComponent* Rig : Rigs)
    {
        if (!Rig || !Rig->GetSkeletalMeshAsset()) continue;
        FirstClip.Reset();
        for (const TArray<FSCClipPlayback>* List : {&Playback, &HeldPlayback})
            for (const FSCClipPlayback& P : *List)
            {
                if (!ClipCatalog->Clips.IsValidIndex(P.Clip) || !AppliesTo(P, Rig)) continue;
                for (const FSCClipBinding& B : ClipCatalog->Clips[P.Clip].Bindings)
                    if (B.Mesh == Rig->GetSkeletalMeshAsset())
                        for (const FSCBoneTrack& T : B.Tracks)
                        {
                            if (!T.bPosition && !T.bRotation) continue;
                            const int32 Other = FirstClip.FindOrAdd(T.Bone, P.Clip);
                            if (Other == P.Clip) continue;
                            Out.Add(Other);
                            Out.Add(P.Clip);
                        }
            }
    }
}
