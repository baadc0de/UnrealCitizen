// The viewer's docked animation lists and transport.
#pragma once
#include "CoreMinimal.h"
#include "SCViewerAnimationList.h"
#include "SCArchive.h"
#include "SCVehicle.h"
#include "Widgets/SCompoundWidget.h"

class SEditableTextBox;
class USCViewerSubsystem;
template<typename ItemType> class SListView;
class ITableRow;
class STableViewBase;

class SSCViewerAnimation : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SSCViewerAnimation) {}
    SLATE_ARGUMENT(USCViewerSubsystem*, Subsystem)
    SLATE_ARGUMENT(TFunction<void()>, Back)
    SLATE_ARGUMENT(TFunction<void()>, Close)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    void RefreshVehicle();
    void SetFilter(const FString& Query);
    bool SelectClip(int32 Index, bool bAdd);
    enum class EAction : uint8 { Play, Pause, Toggle, Stop, Seek, Step, First, Last, Reset, Loop, Speed };
    bool Transport(EAction Action, double Value = 0);
    bool SetSkeleton(bool bShow);
    bool HasSkeleton() const { return bSkeleton && Vehicle(); }
    TSharedRef<SWidget> MakeSkeletonOverlay();
    int32 PaintSkeleton(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer) const;
    ASCVehicle* Vehicle() const;
    int32 ShownCount() const { return Shown.Num(); }
    FString ClipSource(FName Id) const { return Sources.FindRef(Id); }
    const TArray<int32>& Selection() const { return Selected; }

    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
    virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;

private:
    using FItem = FSCViewerAnimationList::FItem;
    struct FRate { ESCClipLoop Loop = ESCClipLoop::Once; float Speed = 1.f; };

    TSharedRef<ITableRow> MakeRow(FItem Row, const TSharedRef<STableViewBase>& Table);
    TSharedRef<SWidget> MakeTransport();
    TSharedRef<SWidget> MakeTabs();
    void Refilter(bool bScrollToTop = true);
    void BuildRows();
    void SetPage(ESCAnimationPage NewPage);
    bool ApplyRow(const FSCViewerAnimationList::FRow& Row);
    const FSCImportedClip* PrimaryClip() const;
    int32 PrimaryIndex() const { return Selected.IsEmpty() ? INDEX_NONE : Selected.Last(); }
    FRate Rate(int32 Index) const;
    bool IsPlaying() const;
    bool HasLiveSelection() const;
    double Frame() const;
    FText RowStatus(const FSCViewerAnimationList::FRow& Row) const;
    void FocusTransport();

    TWeakObjectPtr<USCViewerSubsystem> Subsystem;
    TWeakObjectPtr<ASCVehicle> ListedVehicle;
    TWeakObjectPtr<USCClipCatalog> ListedCatalog;
    FSCViewerAnimationList Model;
    UE::Tasks::TTask<FSCTextResult> SourceTask;
    TMap<FName, FString> Sources;
    bool bSourceRequested = false;
    ESCAnimationPage Page = ESCAnimationPage::Clips;
    FString Query;
    TArray<FItem> Shown;
    TArray<int32> Selected;
    TMap<int32, FRate> Rates;
    TArray<uint64> ConflictOrders;
    TSet<int32> Conflicts;
    uint32 ListGeneration = 0;
    bool bSkeleton = false;
    TSharedPtr<SListView<FItem>> List;
    TSharedPtr<SEditableTextBox> Search;
};
