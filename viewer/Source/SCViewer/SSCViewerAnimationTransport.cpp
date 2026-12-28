// Animation panel actions shared by the controls, keyboard and RPC.
#include "SSCViewerAnimation.h"
#include "SCEnvironment.h"
#include "SCLights.h"
#include "SCRigComponent.h"
#include "SCViewerSubsystem.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "SCViewerAnimation"

ASCVehicle* SSCViewerAnimation::Vehicle() const
{
    ASCVehicle* Current = Subsystem.IsValid() ? Subsystem->GetVehicle() : nullptr;
    return Current && Current == ListedVehicle.Get() && Current->ClipCatalog == ListedCatalog.Get() ? Current : nullptr;
}

void SSCViewerAnimation::RefreshVehicle()
{
    USCViewerSubsystem* S = Subsystem.Get();
    ASCVehicle* Current = S ? S->GetVehicle() : nullptr;
    USCClipCatalog* Catalog = Current ? Current->ClipCatalog.Get() : nullptr;
    if (!ListedVehicle.HasSameIndexAndSerialNumber(TWeakObjectPtr<ASCVehicle>(Current)) ||
        !ListedCatalog.HasSameIndexAndSerialNumber(TWeakObjectPtr<USCClipCatalog>(Catalog)))
    {
        ListedVehicle = Current;
        ListedCatalog = Catalog;
        Selected.Reset();
        Rates.Reset();
        Conflicts.Reset();
        ConflictOrders.Reset();
        bSkeleton = false;
        Page = ESCAnimationPage::Clips;
        SourceTask = {};
        Sources.Reset();
        bSourceRequested = false;
        BuildRows();
        SetFilter(FString());
    }
    if (SourceTask.IsValid() && SourceTask.IsCompleted())
    {
        const FSCTextResult& Result = SourceTask.GetResult();
        if (Result.bOK)
        {
            Sources = FSCViewerAnimationList::ReadSources(Result.Json);
            BuildRows();
            Refilter(false);
        }
        SourceTask = {};
    }
    if (!bSourceRequested && S && Catalog && !Catalog->Clips.IsEmpty() && S->IsVehicleOfThisArchive() &&
        S->GetArchiveState() == ESCArchiveState::Ready && !S->GetLoadedEntity().IsEmpty())
        if (const auto Client = S->GetClient())
        {
            SourceTask = Client->ClipCatalogue(S->GetLoadedEntity());
            bSourceRequested = true;
        }
}

void SSCViewerAnimation::BuildRows()
{
    const ASCVehicle* Current = Vehicle();
    const USCClipCatalog* Catalog = ListedCatalog.Get();
    ++ListGeneration;
    Model.Build(Catalog ? TConstArrayView<FSCImportedClip>(Catalog->Clips) : TConstArrayView<FSCImportedClip>(),
        Current ? TConstArrayView<FSCImportedLightState>(Current->LightStates) : TConstArrayView<FSCImportedLightState>(),
        Current ? Current->Manifest.Root.EntityName : FString(), Sources);
}

bool SSCViewerAnimation::SetSkeleton(bool bShow)
{
    if (bShow && !Vehicle()) return false;
    bSkeleton = bShow;
    return true;
}

void SSCViewerAnimation::Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime)
{
    SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
    RefreshVehicle();
    if (const ASCVehicle* V = Vehicle())
    {
        TArray<uint64> Orders;
        Orders.Reserve(V->Playback.Num() + V->HeldPlayback.Num());
        for (const auto* Layers : {&V->Playback, &V->HeldPlayback})
            for (const FSCClipPlayback& P : *Layers)
                if (!P.bTargeted || P.TargetRig.IsValid()) Orders.Add(P.Order);
        if (Orders != ConflictOrders)
        {
            ConflictOrders = MoveTemp(Orders);
            V->GetClipConflicts(Conflicts);
        }
    }
}

void SSCViewerAnimation::SetFilter(const FString& NewQuery)
{
    Query = NewQuery;
    if (Search && Search->GetText().ToString() != Query) Search->SetText(FText::FromString(Query));
    Refilter();
}

void SSCViewerAnimation::Refilter(bool bScrollToTop)
{
    Model.Filter(Page, Query, Shown);
    if (List)
    {
        if (bScrollToTop) List->ScrollToTop();
        List->RequestListRefresh();
    }
}

void SSCViewerAnimation::SetPage(ESCAnimationPage NewPage)
{
    if (Page == NewPage) return;
    Page = NewPage;
    ++ListGeneration;
    Refilter();
}

bool SSCViewerAnimation::SelectClip(int32 Index, bool bAdd)
{
    const ASCVehicle* V = Vehicle();
    if (!V || !V->ClipCatalog || !V->ClipCatalog->Clips.IsValidIndex(Index) || V->ClipCatalog->Clips[Index].Bindings.IsEmpty()) return false;
    if (!bAdd) Selected.Reset();
    else Selected.Remove(Index);
    Selected.Add(Index);
    return true;
}

const FSCImportedClip* SSCViewerAnimation::PrimaryClip() const
{
    const ASCVehicle* V = Vehicle();
    const int32 Index = PrimaryIndex();
    return V && V->ClipCatalog && V->ClipCatalog->Clips.IsValidIndex(Index) ? &V->ClipCatalog->Clips[Index] : nullptr;
}

SSCViewerAnimation::FRate SSCViewerAnimation::Rate(int32 Index) const
{
    if (const ASCVehicle* V = Vehicle())
        if (const FSCClipPlayback* P = V->FindClipPlayback(Index); P && P->bPlaying)
            return {P->Loop, FMath::Abs(P->Speed)};
    return Rates.FindRef(Index);
}

bool SSCViewerAnimation::IsPlaying() const
{
    const ASCVehicle* V = Vehicle();
    return V && V->Playback.ContainsByPredicate([&](const FSCClipPlayback& P) {
        return !P.bPaused && Selected.Contains(P.Clip) && (!P.bTargeted || P.TargetRig.IsValid());
    });
}

bool SSCViewerAnimation::HasLiveSelection() const
{
    const ASCVehicle* V = Vehicle();
    return V && V->Playback.ContainsByPredicate([&](const FSCClipPlayback& P) { return Selected.Contains(P.Clip); });
}

double SSCViewerAnimation::Frame() const
{
    if (const ASCVehicle* V = Vehicle())
        if (const FSCClipPlayback* P = V->FindClipPlayback(PrimaryIndex())) return P->Frame;
    return 0.;
}

bool SSCViewerAnimation::Transport(EAction Action, double Value)
{
    ASCVehicle* V = Vehicle();
    if (!V) return false;
    if (Action == EAction::Reset)
    {
        V->ResetPreviewPose();
        return true;
    }
    const FSCImportedClip* Clip = PrimaryClip();
    if (!Clip || !FMath::IsFinite(Value)) return false;
    const int32 Index = PrimaryIndex();
    const FRate PoseRate = Rate(Index);
    auto Seek = [&](int32 Frame) { return V->SeekPreviewClip(Index, Frame, PoseRate.Loop, PoseRate.Speed); };
    switch (Action)
    {
    case EAction::Seek: return Seek(FMath::RoundToInt32(FMath::Clamp(Value, 0., double(Clip->LastFrame))));
    case EAction::Step: return (Value == -1 || Value == 1) && V->StepPreviewClip(Index, int32(Value), PoseRate.Loop, PoseRate.Speed);
    case EAction::First: return Seek(0);
    case EAction::Last: return Seek(Clip->LastFrame);
    case EAction::Toggle: Action = IsPlaying() ? EAction::Pause : EAction::Play; break;
    default: break;
    }
    if (Action == EAction::Loop && (Value < 0 || Value > double(ESCClipLoop::PingPong) || Value != FMath::FloorToDouble(Value))) return false;
    if (Action == EAction::Speed && (Value < .25 || Value > 2.)) return false;
    bool bAny = false;
    for (int32 Pick : Selected)
    {
        const FRate Live = Rate(Pick);
        switch (Action)
        {
        case EAction::Play:
            if (const FSCClipPlayback* P = V->FindClipPlayback(Pick); P && P->bPlaying)
                bAny |= V->PausePreviewClip(Pick, false);
            else
                bAny |= V->PlayPreviewClip(Pick, Live.Loop, Live.Speed);
            break;
        case EAction::Pause: bAny |= V->PausePreviewClip(Pick, true); break;
        case EAction::Stop: bAny |= V->StopPreviewClip(Pick); break;
        case EAction::Loop:
        case EAction::Speed:
        {
            FRate NewRate = Live;
            if (Action == EAction::Loop) NewRate.Loop = ESCClipLoop(int32(Value));
            else NewRate.Speed = float(Value);
            NewRate.Speed = FMath::Clamp(NewRate.Speed, .25f, 2.f);
            Rates.Add(Pick, NewRate);
            V->SetPreviewClipRate(Pick, NewRate.Loop, NewRate.Speed);
            bAny = true;
            break;
        }
        default: break;
        }
    }
    return bAny;
}

bool SSCViewerAnimation::ApplyRow(const FSCViewerAnimationList::FRow& Row)
{
    ASCVehicle* V = Vehicle();
    if (!V) return false;
    if (Page == ESCAnimationPage::Lights) return FSCLights::ApplyState(V, Row.Index, Row.Tag);
    if (Page != ESCAnimationPage::Fragments || !V->ClipCatalog || !V->ClipCatalog->Clips.IsValidIndex(Row.Index)) return false;
    const FSCImportedClip& Clip = V->ClipCatalog->Clips[Row.Index];
    if (Clip.Owner.IsEmpty() || FSCImportedClip::SameOwner(Clip.Owner, V->Manifest.Root.EntityName))
        return V->PlayFragment(Row.Fragment, Row.Tag);
    bool bPlayed = false;
    for (USCRigComponent* Rig : FSCEnvironment::ClipRigs(V, Row.Index))
        bPlayed |= V->PlayFragmentAt(Row.Fragment, Row.Tag, Rig);
    return bPlayed;
}

FText SSCViewerAnimation::RowStatus(const FSCViewerAnimationList::FRow& Row) const
{
    const ASCVehicle* V = Vehicle();
    if (!V) return FText::GetEmpty();
    if (Page == ESCAnimationPage::Lights && V->LightStates.IsValidIndex(Row.Index) && V->LightStates[Row.Index].ActiveState == Row.Tag)
        return LOCTEXT("ActiveLight", "ACTIVE");
    if (Page != ESCAnimationPage::Clips) return FText::GetEmpty();
    if (!Row.bPlayable) return LOCTEXT("NoBinding", "NO RIG");
    const FSCClipPlayback* P = V->FindClipPlayback(Row.Index);
    const bool bConflict = Conflicts.Contains(Row.Index);
    if (!P) return FText::GetEmpty();
    if (P->bPlaying && !P->bPaused) return bConflict ? LOCTEXT("PlayingConflict", "PLAYING · CONFLICT") : LOCTEXT("PlayingRow", "PLAYING");
    if (P->bPaused) return bConflict ? LOCTEXT("PausedConflict", "PAUSED · CONFLICT") : LOCTEXT("PausedRow", "PAUSED");
    return bConflict ? LOCTEXT("HeldConflict", "HELD · CONFLICT") : LOCTEXT("HeldRow", "HELD");
}

void SSCViewerAnimation::FocusTransport()
{
    if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::Mouse);
}

FReply SSCViewerAnimation::OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event)
{
    if ((Search && Search->HasKeyboardFocus()) || Page != ESCAnimationPage::Clips || !PrimaryClip() ||
        Event.IsControlDown() || Event.IsAltDown() || Event.IsCommandDown()) return FReply::Unhandled();
    const FKey Key = Event.GetKey();
    if (Key == EKeys::SpaceBar) { if (!Event.IsRepeat()) Transport(EAction::Toggle); }
    else if (Key == EKeys::Left || Key == EKeys::Right) Transport(EAction::Step, Key == EKeys::Right ? 1 : -1);
    else if (Key == EKeys::Home || Key == EKeys::End) Transport(Key == EKeys::Home ? EAction::First : EAction::Last);
    else return FReply::Unhandled();
    return FReply::Handled();
}

FReply SSCViewerAnimation::OnMouseButtonDown(const FGeometry&, const FPointerEvent& Event)
{
    if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    return FReply::Handled().SetUserFocus(AsShared(), EFocusCause::Mouse);
}

#undef LOCTEXT_NAMESPACE
