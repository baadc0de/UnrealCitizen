#if WITH_DEV_AUTOMATION_TESTS
#include "SSCViewerRoot.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SCViewerShell.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
TSharedPtr<SWidget> FindVisible(const TSharedRef<SWidget>& Widget, FName Tag)
{
    Widget->UpdateAllAttributes();
    if (!Widget->GetVisibility().IsVisible()) return nullptr;
    if (Widget->GetTag() == Tag) return Widget;
    FChildren* Children = Widget->GetChildren();
    for (int32 Index = 0; Index < Children->Num(); ++Index)
        if (TSharedPtr<SWidget> Found = FindVisible(Children->GetChildAt(Index), Tag)) return Found;
    return nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCViewerEngineNoticeTest, "SCBridge.Viewer.EngineNotice",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCViewerEngineNoticeTest::RunTest(const FString& Parameters)
{
    const bool bViewer = FString(FApp::GetProjectName()) == TEXT("SCViewer");
    const FString Notice = TEXT("SC Viewer runs on an independently maintained fork of Unreal Engine. It is not an official Epic Games release.");
    const bool bWasOpen = SCViewerShell::IsMenuOpen(nullptr);
    const bool bPassedView = SCViewerShell::MenuPassesView();
    ON_SCOPE_EXIT
    {
        SCViewerShell::SetMenuOpen(nullptr, bWasOpen);
        SCViewerShell::SetMenuPassesView(bPassedView);
    };

    SCViewerShell::SetMenuOpen(nullptr, false);
    const TSharedRef<SSCViewerRoot> Root = SNew(SSCViewerRoot).Subsystem(nullptr);
    const TSharedPtr<SWidget> Start = FindVisible(Root, TEXT("EngineNoticeStart"));
    TestEqual(TEXT("Startup notice matches the application"), Start.IsValid(), bViewer);
    if (Start) TestEqual(TEXT("Startup wording"), StaticCastSharedPtr<STextBlock>(Start)->GetText().ToString(), Notice);

    SCViewerShell::SetMenuOpen(nullptr, true);
    const TSharedPtr<SWidget> About = FindVisible(Root, TEXT("EngineNoticeAbout"));
    TestEqual(TEXT("About is offered in the viewer's F1 menu"), About.IsValid(), bViewer);
    TestFalse(TEXT("Help notice starts closed"), FindVisible(Root, TEXT("EngineNoticeHelp")).IsValid());
    if (About) StaticCastSharedPtr<SButton>(About)->SimulateClick();
    const TSharedPtr<SWidget> Help = FindVisible(Root, TEXT("EngineNoticeHelp"));
    TestEqual(TEXT("Help notice matches the application"), Help.IsValid(), bViewer);
    if (Help)
    {
        const FString Text = StaticCastSharedPtr<STextBlock>(Help)->GetText().ToString();
        TestTrue(TEXT("Help has the notice and both credit lines"), Text.StartsWith(Notice + TEXT("\n"))
            && Text.Contains(TEXT("is a trademark or registered trademark of Epic Games, Inc."))
            && Text.Contains(TEXT("Copyright 1998 - ")) && Text.EndsWith(TEXT("Epic Games, Inc. All rights reserved.")));
    }
    return true;
}
#endif
