// The RPC harness drives the same animation actions as the Slate panel.
#include "SCViewerAnimationRpc.h"
#include "SCRpcExtension.h"
#include "SSCViewerAnimation.h"
#include "SSCViewerPicker.h"

namespace
{
void Animation(const TSharedPtr<FJsonObject>& Body, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply)
{
    const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
    auto Error = [&](const TCHAR* Message) {
        Out->SetBoolField(TEXT("ok"), false);
        Out->SetStringField(TEXT("error"), Message);
        Reply(Out);
    };
    const TSharedPtr<SSCViewerPicker> Picker = SSCViewerPicker::FindForWorld(Host.World());
    const TSharedPtr<SSCViewerAnimation> Panel = Picker ? Picker->GetAnimations() : nullptr;
    if (!Panel) { Error(TEXT("animation panel unavailable")); return; }
    Panel->RefreshVehicle();
    FString Op;
    Body->TryGetStringField(TEXT("op"), Op);
    ASCVehicle* V = Panel->Vehicle();
    using EAction = SSCViewerAnimation::EAction;
    static const TMap<FString, EAction> Actions = {
        {TEXT("play"), EAction::Play}, {TEXT("pause"), EAction::Pause}, {TEXT("stop"), EAction::Stop},
        {TEXT("seek"), EAction::Seek}, {TEXT("step"), EAction::Step}, {TEXT("first"), EAction::First}, {TEXT("last"), EAction::Last},
        {TEXT("reset"), EAction::Reset}, {TEXT("loop"), EAction::Loop}, {TEXT("speed"), EAction::Speed},
    };
    if (Op == TEXT("open")) Picker->ShowAnimations(true);
    else if (Op == TEXT("back")) Picker->ShowAnimations(false);
    else if (Op == TEXT("skeleton"))
    {
        bool bShow = false;
        if (!Body->TryGetBoolField(TEXT("show"), bShow) || !Panel->SetSkeleton(bShow)) { Error(TEXT("skeleton requires show and a loaded vehicle")); return; }
    }
    else if (Op == TEXT("filter"))
    {
        FString Query;
        if (!Body->TryGetStringField(TEXT("query"), Query)) { Error(TEXT("query is required")); return; }
        Panel->SetFilter(Query);
    }
    else if (Op == TEXT("select"))
    {
        int32 Index = INDEX_NONE;
        bool bAdd = false;
        Body->TryGetBoolField(TEXT("add"), bAdd);
        if (!Body->TryGetNumberField(TEXT("clip"), Index) || !Panel->SelectClip(Index, bAdd))
        {
            Error(TEXT("clip must be a playable catalogue index"));
            return;
        }
    }
    else if (const EAction* Action = Actions.Find(Op))
    {
        double Value = 0;
        if ((*Action == EAction::Seek || *Action == EAction::Step || *Action == EAction::Loop || *Action == EAction::Speed) &&
            !Body->TryGetNumberField(TEXT("value"), Value)) { Error(TEXT("value is required")); return; }
        if (!Panel->Transport(*Action, Value)) { Error(TEXT("transport action refused")); return; }
    }
    else if (Op == TEXT("list"))
    {
        TArray<TSharedPtr<FJsonValue>> Clips;
        if (V && V->ClipCatalog)
            for (int32 I = 0; I < V->ClipCatalog->Clips.Num(); ++I)
            {
                const FSCImportedClip& Clip = V->ClipCatalog->Clips[I];
                const auto Row = MakeShared<FJsonObject>();
                Row->SetNumberField(TEXT("clip"), I);
                Row->SetStringField(TEXT("id"), Clip.Id.ToString());
                Row->SetStringField(TEXT("name"), Clip.DisplayName);
                Row->SetStringField(TEXT("owner"), Clip.Owner);
                Row->SetStringField(TEXT("source"), Panel->ClipSource(Clip.Id));
                Row->SetNumberField(TEXT("last_frame"), Clip.LastFrame);
                Row->SetBoolField(TEXT("playable"), !Clip.Bindings.IsEmpty());
                Clips.Add(MakeShared<FJsonValueObject>(Row));
            }
        Out->SetArrayField(TEXT("clips"), MoveTemp(Clips));
    }
    else if (!Op.IsEmpty() && Op != TEXT("state")) { Error(TEXT("unknown animation operation")); return; }

    Out->SetBoolField(TEXT("ok"), true);
    Out->SetBoolField(TEXT("open"), Picker->ShowsAnimations());
    Out->SetBoolField(TEXT("skeleton"), Panel->HasSkeleton());
    Out->SetNumberField(TEXT("visible_rows"), Panel->ShownCount());
    TArray<TSharedPtr<FJsonValue>> Selected;
    if (V)
        for (int32 Index : Panel->Selection())
        {
            const auto Row = MakeShared<FJsonObject>();
            Row->SetNumberField(TEXT("clip"), Index);
            if (const FSCClipPlayback* P = V->FindClipPlayback(Index))
            {
                Row->SetNumberField(TEXT("frame"), P->Frame);
                Row->SetNumberField(TEXT("speed"), P->Speed);
                Row->SetBoolField(TEXT("playing"), P->bPlaying && !P->bPaused);
                Row->SetBoolField(TEXT("paused"), P->bPaused);
            }
            Selected.Add(MakeShared<FJsonValueObject>(Row));
        }
    Out->SetArrayField(TEXT("selected"), MoveTemp(Selected));
    Reply(Out);
}

class FAnimationRpc final : public ISCRpcExtension
{
    void Routes(TMap<FString, FRoute>& Out) override { Out.Add(TEXT("/animation"), Animation); }
};
}

void RegisterViewerAnimationRpc()
{
    SCRpcExtensions::Add(TEXT("ViewerAnimation"), MakeShared<FAnimationRpc>());
}

void UnregisterViewerAnimationRpc()
{
    SCRpcExtensions::Remove(TEXT("ViewerAnimation"));
}
