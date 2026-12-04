// SCBridge.Automation.CommandOwnership (WP-N1b review): the sc.* commands belong to the process while any automation
// user lives. The first user ending, with another still alive, leaves them registered, and a command run in a world
// without a viewer resolves to the newest live user. The last user leaving unregisters them. Two-client routing in PIE:
// UnrealCitizen.Sim.PIE.ConsoleRouting.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "HAL/IConsoleManager.h"
#include "SCViewerAutomation.h"
#include "SCViewerSubsystem.h"
#include "UObject/Package.h"
#include "Engine/GameInstance.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCViewerAutomationOwnershipTest, "SCBridge.Automation.CommandOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCViewerAutomationOwnershipTest::RunTest(const FString&)
{
    if (SCViewerAutomationCommands::Users() != 0)
    {
        AddInfo(TEXT("VIEWER_OWNERSHIP skipped: a viewer is running in this process; the ownership sequence needs none"));
        return true;
    }
    const TCHAR* Probe = TEXT("sc.Test.OwnershipProbe");
    // Keys only: two viewer objects in two uninitialised game instances (the class must live within one).
    USCViewerSubsystem* A = NewObject<USCViewerSubsystem>(NewObject<UGameInstance>(GetTransientPackage()));
    USCViewerSubsystem* B = NewObject<USCViewerSubsystem>(NewObject<UGameInstance>(GetTransientPackage()));
    USCViewerSubsystem* Ran = nullptr;
    TestFalse(TEXT("first user registers"), SCViewerAutomationCommands::Acquire(*A));
    FSCViewerAutomation::AddCommand(Probe, TEXT("test"), [&Ran](const TArray<FString>&) { Ran = FSCAutomationTarget().Get(); });
    TestTrue(TEXT("second user finds them registered"), SCViewerAutomationCommands::Acquire(*B));
    TestEqual(TEXT("two users"), SCViewerAutomationCommands::Users(), 2);
    // The first owner ends: the commands stay and act on the user that remains.
    SCViewerAutomationCommands::Release(A);
    TestNotNull(TEXT("still registered after the first owner ends"), IConsoleManager::Get().FindConsoleObject(Probe, false));
    IConsoleManager::Get().ProcessUserConsoleInput(Probe, *GLog, nullptr);
    TestEqual(TEXT("resolved to the remaining user"), Ran, B);
    SCViewerAutomationCommands::Release(B);
    TestEqual(TEXT("no users"), SCViewerAutomationCommands::Users(), 0);
    TestNull(TEXT("unregistered with the last user"), IConsoleManager::Get().FindConsoleObject(Probe, false));
    return true;
}
#endif
