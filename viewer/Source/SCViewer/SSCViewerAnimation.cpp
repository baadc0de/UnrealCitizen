// Docked Slate panel in the viewer's shared HUD style.
#include "SSCViewerAnimation.h"
#include "SCViewerSubsystem.h"
#include "UI/SCHudStyle.h"
#include "Brushes/SlateColorBrush.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SCViewerAnimation"
using namespace SCHudStyle;

namespace
{
const FEditableTextBoxStyle& SearchStyle()
{
    static const FEditableTextBoxStyle Style = FEditableTextBoxStyle(FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"))
        .SetBackgroundImageNormal(FSlateColorBrush(PaperDim()))
        .SetBackgroundImageHovered(FSlateColorBrush(PaperDim()))
        .SetBackgroundImageFocused(FSlateColorBrush(PaperDim()))
        .SetForegroundColor(Ink()).SetFocusedForegroundColor(Ink()).SetPadding(FMargin(8, 5));
    return Style;
}

TSharedRef<SWidget> Button(const TAttribute<FText>& Text, FOnClicked OnClick, const TAttribute<bool>& Enabled = true,
                           const TAttribute<bool>& Current = false)
{
    return SNew(SButton).ButtonStyle(&FlatButton()).IsEnabled(Enabled).OnClicked(MoveTemp(OnClick)).ContentPadding(FMargin(8, 5))
        [Txt(Text, Label(), TAttribute<FSlateColor>::CreateLambda([Current] { return Current.Get() ? Accent() : Ink(); }))];
}

TSharedRef<STextBlock> RowText(const FString& Text, const FSlateFontInfo& Font, const FLinearColor& Color)
{
    return SNew(STextBlock).Text(FText::FromString(Text)).Font(Font).ColorAndOpacity(Color).OverflowPolicy(ETextOverflowPolicy::Ellipsis);
}
}

void SSCViewerAnimation::Construct(const FArguments& Args)
{
    Subsystem = Args._Subsystem;
    static const FTableViewStyle ListStyle = FTableViewStyle().SetBackgroundBrush(FSlateColorBrush(Paper()));
    const FText FilterHint = LOCTEXT("Filter", "Filter by name or tag");
    SetClipping(EWidgetClipping::ClipToBounds);
    ChildSlot
    [
        Panel(LOCTEXT("Title", "Animation"), LOCTEXT("Keys", "F1 closes"),
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth()
                [Button(LOCTEXT("Back", "‹  VIEWER MENU"), FOnClicked::CreateLambda([Back = Args._Back] {
                    if (Back) Back();
                    return FReply::Handled();
                }))]
                + SHorizontalBox::Slot().FillWidth(1)
                + SHorizontalBox::Slot().AutoWidth()
                [
                    Button(TAttribute<FText>::CreateLambda([this] {
                        return HasSkeleton() ? LOCTEXT("SkeletonOn", "SKELETON ON") : LOCTEXT("SkeletonOff", "SKELETON OFF");
                    }), FOnClicked::CreateLambda([this] {
                        SetSkeleton(!HasSkeleton());
                        return FReply::Handled();
                    }), TAttribute<bool>::CreateLambda([this] { return Vehicle() != nullptr; }),
                    TAttribute<bool>::CreateSP(this, &SSCViewerAnimation::HasSkeleton))
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [Button(LOCTEXT("Close", "CLOSE"), FOnClicked::CreateLambda([Close = Args._Close] {
                    if (Close) Close();
                    return FReply::Handled();
                }))]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, GridUnit)
            [MakeTabs()]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, GridUnit)
            [
                SNew(SOverlay)
                + SOverlay::Slot()
                [
                    SAssignNew(Search, SEditableTextBox).Style(&SearchStyle()).Font(Body()).AccessibleText(FilterHint)
                    .OnTextChanged_Lambda([this](const FText& Text) {
                        if (Query == Text.ToString()) return;
                        Query = Text.ToString();
                        Refilter();
                    })
                ]
                + SOverlay::Slot().VAlign(VAlign_Center).Padding(GridUnit, 0)
                [
                    SNew(STextBlock).Font(Body()).ColorAndOpacity(Ink2()).Text(FilterHint)
                    .Visibility_Lambda([this] { return Query.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                ]
            ]
            + SVerticalBox::Slot().FillHeight(1)
            [
                SNew(SOverlay)
                + SOverlay::Slot()
                [
                    SAssignNew(List, SListView<FItem>).ListViewStyle(&ListStyle).ListItemsSource(&Shown)
                    .SelectionMode(ESelectionMode::None).OnGenerateRow(this, &SSCViewerAnimation::MakeRow)
                ]
                + SOverlay::Slot().VAlign(VAlign_Top).Padding(GridUnit)
                [
                    SNew(STextBlock).Font(Body()).ColorAndOpacity(Ink2()).AutoWrapText(true)
                    .Visibility_Lambda([this] { return Shown.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                    .Text_Lambda([this] {
                        if (!Vehicle()) return LOCTEXT("NoVehicle", "Load a vehicle to see its animations.");
                        return Query.IsEmpty() ? LOCTEXT("NoRecords", "There are no entries in this list.") : LOCTEXT("NoMatches", "No matches.");
                    })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, GridUnit, 0, 0)
            [MakeTransport()])
    ];
    RefreshVehicle();
}

TSharedRef<SWidget> SSCViewerAnimation::MakeTabs()
{
    TSharedRef<SHorizontalBox> Tabs = SNew(SHorizontalBox);
    const FText Labels[] = {LOCTEXT("Clips", "CLIPS"), LOCTEXT("Fragments", "FRAGMENTS"), LOCTEXT("Lights", "LIGHT STATES")};
    for (uint8 I = 0; I < uint8(ESCAnimationPage::Count); ++I)
    {
        const ESCAnimationPage Target = ESCAnimationPage(I);
        Tabs->AddSlot().FillWidth(1).Padding(0, 0, I == 2 ? 0 : 4, 0)
        [
            SNew(SBorder).BorderImage(White()).Padding(0, 0, 0, FocusWidth)
            .BorderBackgroundColor_Lambda([this, Target] { return Page == Target ? Accent() : Rule(); })
            [Button(Labels[I], FOnClicked::CreateLambda([this, Target] { SetPage(Target); FocusTransport(); return FReply::Handled(); }))]
        ];
    }
    return Tabs;
}

TSharedRef<ITableRow> SSCViewerAnimation::MakeRow(FItem Row, const TSharedRef<STableViewBase>& Table)
{
    static const FTableRowStyle Style = FTableRowStyle()
        .SetEvenRowBackgroundBrush(FSlateColorBrush(Paper())).SetOddRowBackgroundBrush(FSlateColorBrush(Paper()))
        .SetEvenRowBackgroundHoveredBrush(FSlateColorBrush(PaperDim())).SetOddRowBackgroundHoveredBrush(FSlateColorBrush(PaperDim()));
    if (Row->bHeading)
        return SNew(STableRow<FItem>, Table).Style(&Style).Padding(0)
        [
            SNew(SBorder).BorderImage(White()).BorderBackgroundColor(PaperDim()).Padding(FMargin(8, 6))
            .ToolTipText(FText::FromString(Row->Owner))
            [
                SNew(STextBlock).Text(FText::FromString(Caps(Row->Name.Replace(TEXT("_"), TEXT(" ")))))
                .Font(Section()).ColorAndOpacity(Ink()).AutoWrapText(true)
            ]
        ];

    const uint32 Generation = ListGeneration;
    const bool bClip = Page == ESCAnimationPage::Clips;
    auto SelectedRow = [this, Row, Generation] { return Generation == ListGeneration && Selected.Contains(Row->Index); };
    TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);
    if (bClip)
        Content->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
        [
            SNew(SCheckBox).IsEnabled(Row->bPlayable).ToolTipText(LOCTEXT("Compose", "Add this clip to the playback selection"))
            .IsChecked_Lambda([SelectedRow] { return SelectedRow() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
            .OnCheckStateChanged_Lambda([this, Row, Generation](ECheckBoxState State) {
                if (Generation != ListGeneration) return;
                if (State == ECheckBoxState::Checked) SelectClip(Row->Index, true);
                else Selected.Remove(Row->Index);
                FocusTransport();
            })
        ];

    Content->AddSlot().FillWidth(1)
    [
        SNew(SButton).ButtonStyle(&RowButton()).ContentPadding(FMargin(8, 5))
        .ToolTipText(FText::FromString(Row->Name + (Row->Detail.IsEmpty() ? FString() : TEXT("\n") + Row->Detail)
            + (Row->Sidecar.IsEmpty() ? FString() : TEXT("\n") + Row->Sidecar)))
        .OnClicked_Lambda([this, Row, Generation, bClip, SelectedRow] {
            if (Generation == ListGeneration)
            {
                if (bClip) SelectClip(Row->Index, SelectedRow());
                else ApplyRow(*Row);
                FocusTransport();
            }
            return FReply::Handled();
        })
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1)
                [RowText(Row->Name, Body(), Row->bPlayable ? Ink() : Ink2())]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)
                [Row->Summary.IsEmpty() ? SNullWidget::NullWidget : Chip(FText::FromString(Row->Summary), Ink2())]
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1)
                [RowText(Row->Detail, Label(), Ink2())]
                + SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)
                [
                    SNew(STextBlock).Font(Label())
                    .ColorAndOpacity_Lambda([this, Row, bClip] { return bClip && Conflicts.Contains(Row->Index) ? Alert() : Accent(); })
                    .Text_Lambda([this, Row, Generation] { return Generation == ListGeneration ? RowStatus(*Row) : FText::GetEmpty(); })
                ]
            ]
        ]
    ];
    return SNew(STableRow<FItem>, Table).Style(&Style).Padding(0)
    [
        SNew(SBorder).BorderImage(White()).Padding(0)
        .BorderBackgroundColor_Lambda([SelectedRow] { return SelectedRow() ? PaperDim() : FLinearColor::Transparent; })
        [Content]
    ];
}

TSharedRef<SWidget> SSCViewerAnimation::MakeTransport()
{
    const auto HasClip = TAttribute<bool>::CreateLambda([this] { return PrimaryClip() != nullptr; });
    const auto HasLive = TAttribute<bool>::CreateSP(this, &SSCViewerAnimation::HasLiveSelection);
    auto Action = [this](EAction Which, double Value = 0.) {
        return FOnClicked::CreateLambda([this, Which, Value] {
            Transport(Which, Value);
            FocusTransport();
            return FReply::Handled();
        });
    };
    return SNew(SVerticalBox)
        .Visibility_Lambda([this] { return Page == ESCAnimationPage::Clips ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
        + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[HRule()]
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
            [
                SNew(STextBlock).Font(Body()).ColorAndOpacity(Ink()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                .Text_Lambda([this] {
                    const FSCImportedClip* Clip = PrimaryClip();
                    if (!Clip) return LOCTEXT("PickClip", "Select clips to play");
                    const FText Name = FText::FromString(FSCViewerAnimationList::ClipLabel(*Clip));
                    return Selected.Num() > 1 ? FText::Format(LOCTEXT("Selection", "{0}  ·  {1} selected"), Name, Selected.Num()) : Name;
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0).VAlign(VAlign_Center)
            [Txt(TAttribute<FText>::CreateLambda([this] {
                const FSCImportedClip* Clip = PrimaryClip();
                return Clip ? FText::FromString(FString::Printf(TEXT("%d / %d  ·  %g fps"), FMath::RoundToInt32(Frame()), Clip->LastFrame, Clip->Fps))
                            : FText::GetEmpty();
            }), Label(), Ink2())]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 5)
        [
            SNew(SSlider).Style(&Slider()).IsEnabled(HasClip).SliderBarColor(Rule()).SliderHandleColor(Accent())
            .PreventThrottling(true).ToolTipText(LOCTEXT("Scrub", "Scrub the selected clip to an exact frame"))
            .Value_Lambda([this] {
                const FSCImportedClip* Clip = PrimaryClip();
                return Clip && Clip->LastFrame > 0 ? float(Frame() / Clip->LastFrame) : 0.f;
            })
            .OnValueChanged_Lambda([this](float Value) {
                if (const FSCImportedClip* Clip = PrimaryClip()) Transport(EAction::Seek, double(Value) * Clip->LastFrame);
            })
        ]
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [Button(TAttribute<FText>::CreateLambda([this] { return IsPlaying() ? LOCTEXT("Pause", "PAUSE") : LOCTEXT("Play", "PLAY"); }), Action(EAction::Toggle), HasClip)]
            + SHorizontalBox::Slot().AutoWidth()[Button(LOCTEXT("Stop", "STOP"), Action(EAction::Stop), HasLive)]
            + SHorizontalBox::Slot().AutoWidth()[Button(LOCTEXT("First", "FIRST"), Action(EAction::First), HasClip)]
            + SHorizontalBox::Slot().AutoWidth()[Button(LOCTEXT("Last", "LAST"), Action(EAction::Last), HasClip)]
            + SHorizontalBox::Slot().FillWidth(1)
            + SHorizontalBox::Slot().AutoWidth()
            [Button(LOCTEXT("Reset", "RESET POSE"), Action(EAction::Reset), TAttribute<bool>::CreateLambda([this] { return Vehicle() != nullptr; }))]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [Button(LOCTEXT("Once", "ONCE"), Action(EAction::Loop, 0), HasClip,
                TAttribute<bool>::CreateLambda([this] { return Rate(PrimaryIndex()).Loop == ESCClipLoop::Once; }))]
            + SHorizontalBox::Slot().AutoWidth()
            [Button(LOCTEXT("Loop", "LOOP"), Action(EAction::Loop, 1), HasClip,
                TAttribute<bool>::CreateLambda([this] { return Rate(PrimaryIndex()).Loop == ESCClipLoop::Loop; }))]
            + SHorizontalBox::Slot().AutoWidth()
            [Button(LOCTEXT("PingPong", "PING-PONG"), Action(EAction::Loop, 2), HasClip,
                TAttribute<bool>::CreateLambda([this] { return Rate(PrimaryIndex()).Loop == ESCClipLoop::PingPong; }))]
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(8, 0)
            [
                SNew(SSlider).Style(&Slider()).IsEnabled(HasClip).SliderBarColor(Rule()).SliderHandleColor(Accent())
                .MinValue(.25f).MaxValue(2.f).StepSize(.05f).MouseUsesStep(true)
                .ToolTipText(LOCTEXT("Speed", "Playback speed, 0.25× to 2×"))
                .Value_Lambda([this] { return FMath::Clamp(Rate(PrimaryIndex()).Speed, .25f, 2.f); })
                .OnValueChanged_Lambda([this](float Speed) { Transport(EAction::Speed, Speed); })
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [Txt(TAttribute<FText>::CreateLambda([this] {
                return FText::FromString(FString::Printf(TEXT("%.2f×"), Rate(PrimaryIndex()).Speed));
            }), Label(), Ink2())]
        ];
}

#undef LOCTEXT_NAMESPACE
