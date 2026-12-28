// Clip, fragment and light-state rows come from the imported vehicle records.
#include "SCViewerAnimationList.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace
{
bool SharesReceiver(const FSCImportedClip& A, const FSCImportedClip& B)
{
    if (!A.ReceiverPorts.IsEmpty() && !B.ReceiverPorts.IsEmpty() && !A.ReceiverPorts.ContainsByPredicate(
        [&](const FString& Port) { return B.ReceiverPorts.Contains(Port); })) return false;
    return A.Bindings.ContainsByPredicate([&](const FSCClipBinding& X) {
        return X.Mesh && B.Bindings.ContainsByPredicate([&](const FSCClipBinding& Y) { return X.Mesh == Y.Mesh; });
    });
}

void DistinguishReceivers(TArray<FSCViewerAnimationList::FItem>& Rows, TConstArrayView<FSCImportedClip> Clips)
{
    TMap<FString, TArray<int32>> Labels;
    for (int32 I = 0; I < Rows.Num(); ++I)
    {
        const auto& Row = *Rows[I];
        Labels.FindOrAdd(Row.Owner + TEXT("\n") + Row.Name + TEXT("\n") + Row.Tag.ToString()).Add(I);
    }
    for (const auto& Pair : Labels)
    {
        const TArray<int32>& Items = Pair.Value;
        if (Items.Num() < 2) continue;
        TArray<TArray<FName>> Joints;
        TMap<FName, int32> Uses;
        for (int32 Item : Items)
        {
            TArray<FName>& Names = Joints.AddDefaulted_GetRef();
            for (const FSCClipBinding& B : Clips[Rows[Item]->Index].Bindings)
                if (B.Mesh)
                    for (const FSCBoneTrack& T : B.Tracks)
                        if ((T.bPosition || T.bRotation) && T.Bone >= 0 && T.Bone < B.Mesh->GetRefSkeleton().GetNum())
                            Names.AddUnique(B.Mesh->GetRefSkeleton().GetBoneName(T.Bone));
            Names.Sort(FNameLexicalLess());
            for (FName Name : Names) ++Uses.FindOrAdd(Name);
        }
        for (int32 I = 0; I < Items.Num(); ++I)
        {
            auto Row = MakeShared<FSCViewerAnimationList::FRow>(*Rows[Items[I]]);
            const FName* Joint = Joints[I].FindByPredicate([&](FName Name) { return Uses.FindRef(Name) == 1; });
            FString Receiver = FString::Join(Clips[Row->Index].ReceiverPorts, TEXT(", "));
            if (Receiver.IsEmpty())
                Receiver = Joint ? Joint->ToString().Replace(TEXT("_"), TEXT(" ")) : FString::Printf(TEXT("#%d"), Row->Index);
            Row->Name += TEXT("  ·  ") + Receiver;
            Row->Search += TEXT(" ") + Receiver;
            Rows[Items[I]] = Row;
        }
    }
}
}

FString FSCViewerAnimationList::ClipLabel(const FSCImportedClip& Clip)
{
    const FString& Label = Clip.DisplayName.IsEmpty() ? Clip.Name : Clip.DisplayName;
    FString Action;
    // The exported interior label repeats the owner before the action.
    if (Label.Split(TEXT(" — "), nullptr, &Action) && !Action.IsEmpty()) return Action;
    const FString Path = Label.Replace(TEXT("\\"), TEXT("/"));
    return Path.Contains(TEXT("/")) ? FPaths::GetBaseFilename(Path) : Label;
}

TMap<FName, FString> FSCViewerAnimationList::ReadSources(const FString& Json)
{
    TMap<FName, FString> Sources;
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root) return Sources;
    const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
    if (!Root->TryGetArrayField(TEXT("clips"), Records)) return Sources;
    for (const TSharedPtr<FJsonValue>& Item : *Records)
    {
        const TSharedPtr<FJsonObject>* Record = nullptr;
        FString Id, Kind;
        if (!Item->TryGetObject(Record) || !*Record || !(*Record)->TryGetStringField(TEXT("id"), Id) || Id.IsEmpty() ||
            !(*Record)->TryGetStringField(TEXT("source"), Kind) || Kind.IsEmpty()) continue;
        Sources.Add(FName(*Id), Kind == TEXT("DbaOnly") ? FString(TEXT("DBA")) : MoveTemp(Kind));
    }
    return Sources;
}

void FSCViewerAnimationList::Build(TConstArrayView<FSCImportedClip> Clips, TConstArrayView<FSCImportedLightState> Lights, const FString& RootOwner,
                                   const TMap<FName, FString>& Sources)
{
    for (TArray<FItem>& Page : Pages) Page.Reset();
    const FString Root = RootOwner.IsEmpty() ? FString(TEXT("Vehicle")) : RootOwner;
    auto Owner = [&](const FString& Id) { return Id.IsEmpty() || FSCImportedClip::SameOwner(Id, RootOwner) ? Root : Id; };
    auto Add = [&](ESCAnimationPage Page, FRow Row) {
        Row.Search += TEXT(" ") + Row.Name + TEXT(" ") + Row.Summary + TEXT(" ") + Row.Detail + TEXT(" ") + Row.Owner;
        Pages[uint8(Page)].Add(MakeShared<FRow>(MoveTemp(Row)));
    };
    for (int32 Index = 0; Index < Clips.Num(); ++Index)
    {
        const FSCImportedClip& Clip = Clips[Index];
        FRow Row;
        Row.Index = Index;
        Row.bPlayable = !Clip.Bindings.IsEmpty();
        Row.Owner = Owner(Clip.Owner);
        Row.Name = ClipLabel(Clip);
        Row.Sidecar = Clip.Source;
        if (const FString* Source = Sources.Find(Clip.Id)) Row.Summary = *Source;
        else Row.Summary = FPaths::GetExtension(Clip.Source);
        if (Clip.Fps > 0) Row.Summary += FString::Printf(TEXT("%s%.2f s"), Row.Summary.IsEmpty() ? TEXT("") : TEXT("  ·  "), Clip.LastFrame / Clip.Fps);
        Row.Search = Clip.Name + TEXT(" ") + Clip.DisplayName + TEXT(" ") + Clip.Id.ToString();
        TArray<FString> Detail;
        if (Clip.bBoomerang) Detail.Add(TEXT("Boomerang"));
        for (const FSCClipFragment& F : Clip.Fragments)
        {
            Detail.AddUnique(F.Fragment.ToString());
            TArray<FName> Tags = F.FragmentTags;
            for (FName Tag : F.Tags) Tags.AddUnique(Tag);
            for (FName Tag : Tags) Detail.AddUnique(Tag.ToString());
            if (!Row.bPlayable || F.Fragment.IsNone() || F.OptionWeight <= 0) continue;
            if (Tags.IsEmpty()) Tags.Add(NAME_None);
            for (FName Tag : Tags)
            {
                if (Pages[uint8(ESCAnimationPage::Fragments)].ContainsByPredicate([&](const FItem& Entry) {
                    return FSCImportedClip::SameOwner(Entry->Owner, Row.Owner) && Entry->Fragment == F.Fragment && Entry->Tag == Tag &&
                        (Entry->Index == Index || Row.Owner == Root || SharesReceiver(Clips[Entry->Index], Clip));
                })) continue;
                FRow Fragment;
                Fragment.Index = Index;
                Fragment.bPlayable = true;
                Fragment.Owner = Row.Owner;
                Fragment.Name = F.Fragment.ToString();
                Fragment.Detail = Tag.IsNone() ? FString() : Tag.ToString();
                Fragment.Fragment = F.Fragment;
                Fragment.Tag = Tag;
                Add(ESCAnimationPage::Fragments, MoveTemp(Fragment));
            }
        }
        Row.Detail = FString::Join(Detail, TEXT("  ·  "));
        Add(ESCAnimationPage::Clips, MoveTemp(Row));
    }
    for (int32 Index = 0; Index < Lights.Num(); ++Index)
    {
        const FSCImportedLightState& Light = Lights[Index];
        for (const auto& Pair : Light.AuthoredStates)
        {
            FRow Row;
            Row.Index = Index;
            Row.bPlayable = true;
            Row.Owner = Owner(Light.OwnerEntity);
            Row.Name = Light.Name;
            Row.Detail = Pair.Key.ToString();
            Row.Tag = Pair.Key;
            Add(ESCAnimationPage::Lights, MoveTemp(Row));
        }
    }
    DistinguishReceivers(Pages[uint8(ESCAnimationPage::Clips)], Clips);
    DistinguishReceivers(Pages[uint8(ESCAnimationPage::Fragments)], Clips);
    for (TArray<FItem>& Page : Pages)
        Page.StableSort([&](const FItem& A, const FItem& B) {
            if (A->Owner != B->Owner)
            {
                if (A->Owner == Root || B->Owner == Root) return A->Owner == Root;
                return A->Owner < B->Owner;
            }
            return A->Name == B->Name ? A->Detail < B->Detail : A->Name < B->Name;
        });
}

void FSCViewerAnimationList::Filter(ESCAnimationPage Page, const FString& Query, TArray<FItem>& Out) const
{
    Out.Reset();
    TArray<FString> Words;
    Query.ParseIntoArrayWS(Words);
    for (const FItem& Item : Pages[uint8(Page)])
    {
        if (Words.ContainsByPredicate([&](const FString& Word) { return !Item->Search.Contains(Word); })) continue;
        if (Out.IsEmpty() || Out.Last()->Owner != Item->Owner)
        {
            TSharedRef<FRow> Heading = MakeShared<FRow>();
            Heading->bHeading = true;
            Heading->Owner = Item->Owner;
            const FString OwnerPath = Item->Owner.Replace(TEXT("\\"), TEXT("/"));
            if (OwnerPath.Contains(TEXT("/"))) Heading->Name = FPaths::GetBaseFilename(OwnerPath);
            else if (!OwnerPath.Split(TEXT("."), nullptr, &Heading->Name)) Heading->Name = OwnerPath;
            Out.Add(Heading);
        }
        Out.Add(Item);
    }
}
