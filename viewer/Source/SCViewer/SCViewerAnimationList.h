// Owned catalogue rows for the animation panel's three filtered lists.
#pragma once
#include "CoreMinimal.h"
#include "SCClipCatalog.h"
#include "SCLightState.h"

enum class ESCAnimationPage : uint8 { Clips, Fragments, Lights, Count };

struct FSCViewerAnimationList
{
    struct FRow
    {
        int32 Index = INDEX_NONE;
        bool bHeading = false;
        bool bPlayable = false;
        FString Owner, Name, Summary, Detail, Sidecar, Search;
        FName Fragment, Tag;
    };
    using FItem = TSharedPtr<const FRow>;

    static FString ClipLabel(const FSCImportedClip& Clip);
    static TMap<FName, FString> ReadSources(const FString& Json);
    void Build(TConstArrayView<FSCImportedClip> Clips, TConstArrayView<FSCImportedLightState> Lights, const FString& RootOwner,
               const TMap<FName, FString>& Sources = {});
    void Filter(ESCAnimationPage Page, const FString& Query, TArray<FItem>& Out) const;

private:
    TArray<FItem> Pages[uint8(ESCAnimationPage::Count)];
};
