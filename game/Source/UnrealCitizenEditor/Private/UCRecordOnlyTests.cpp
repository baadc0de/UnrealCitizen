// WP-F10 §4 "Record-only startup": a prepared scenario started in the editor the way a packaged game starts it. The editor
// is launched with -Scenario=<id> -ScenarioRecordOnly -SCNoArchive. The harness hides the definition and leaves
// only the record's bundle under SCPacks. One PIE client must reach Running from those files,
// with no archive opened, the streamed environment package equal to the record's environment_level and the vehicle's to
// its vehicle_level.
//   UnrealCitizen.Scenario.RecordOnly
// Skipped (with a note) without those switches.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationEditorCommon.h"
#include "UCScenario.h"
#include "UCScenarioSubsystem.h"
#include "UCSettings.h"
#include "UCStreamedLevel.h"

namespace
{
UWorld* PieWorldOf()
{
    for (const FWorldContext& C : GEngine->GetWorldContexts())
        if (C.WorldType == EWorldType::PIE && C.World() && C.World()->HasBegunPlay()) return C.World();
    return nullptr;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCRecordOnlyTest, "UnrealCitizen.Scenario.RecordOnly", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCRecordOnlyTest::RunTest(const FString&)
{
    const FString Id = UUCSettings::Get()->ResolveScenario();
    const TCHAR* CommandLine = FCommandLine::Get();
    if (Id.IsEmpty() || !UUCScenarioSubsystem::RecordOnly(CommandLine) || !USCViewerSubsystem::NoArchive())
    {
        AddInfo(TEXT("UCRECORDONLY skipped: start the editor with -Scenario=<id> -ScenarioRecordOnly -SCNoArchive"));
        return true;
    }
    TestFalse(TEXT("the source definition is renamed away"), FUCScenario::Exists(Id));
    const FString Content = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
    TArray<FString> Packs;
    IFileManager::Get().FindFilesRecursive(Packs, *(Content / TEXT("SCPacks")), TEXT("*.ucpack"), true, false);
    TestEqual(TEXT("only one pack is staged"), Packs.Num(), 1);
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Viewer")));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] {
        FRequestPlaySessionParams Params;
        Params.WorldType = EPlaySessionWorldType::PlayInEditor;
        Params.SessionDestination = EPlaySessionDestinationType::InProcess;
        ULevelEditorPlaySettings* Settings = NewObject<ULevelEditorPlaySettings>(GetTransientPackage());
        Settings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
        Settings->SetPlayNumberOfClients(1);
        Settings->SetRunUnderOneProcess(true);
        Settings->bLaunchSeparateServer = false;
        Params.EditorPlaySettings = Settings;
        GEditor->RequestPlaySession(Params);
        return true;
    }));
    const TSharedRef<double> Start = MakeShared<double>(-1.0);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Id, Content, Packs, Start] {
        if (*Start < 0) *Start = FPlatformTime::Seconds();
        UWorld* W = PieWorldOf();
        const UUCScenarioSubsystem* S = W ? UUCScenarioSubsystem::Get(W) : nullptr;
        const USCViewerSubsystem* V = W ? USCViewerSubsystem::Get(W) : nullptr;
        const bool bTimedOut = FPlatformTime::Seconds() - *Start > 900.0;
        if (S && (S->GetState() == UUCScenarioSubsystem::EState::Refused || S->GetState() == UUCScenarioSubsystem::EState::Failed))
        {
            AddError(FString::Printf(TEXT("scenario %s %s: %s"), *Id, UUCScenarioSubsystem::StateName(S->GetState()), *S->GetProblem()));
            return true;
        }
        if (!bTimedOut && (!S || S->GetState() != UUCScenarioSubsystem::EState::Running)) return false;
        if (bTimedOut)
        {
            AddError(FString::Printf(TEXT("scenario %s did not reach Running within 900 s (state %s)"), *Id,
                                     S ? UUCScenarioSubsystem::StateName(S->GetState()) : TEXT("no subsystem")));
            return true;
        }
        const FUCPrepared& Record = S->GetPrepared();
        if (TestTrue(TEXT("the record names a staged bundle"), Record.Bundle.IsSet() && Packs.Num() == 1))
            TestEqual(TEXT("the staged pack is the record's bundle"), Packs[0], Content / Record.Bundle->Pack);
        const FString Environment = UCStreamedLevel::PackageOf(W, V ? V->GetEnvironment() : nullptr);
        const FString Vehicle = UCStreamedLevel::PackageOf(W, V ? V->GetVehicle() : nullptr);
        AddInfo(FString::Printf(TEXT("UCRECORDONLY scenario=%s state=running seconds=%.1f archive_state=%d environment_level=%s streamed=%s vehicle_level=%s streamed=%s"),
                                *Id, FPlatformTime::Seconds() - *Start, V ? int32(V->GetArchiveState()) : -1, *Record.EnvironmentLevel, *Environment,
                                *Record.VehicleLevel, *Vehicle));
        TestTrue(TEXT("no archive opened"), V && V->GetArchiveState() == ESCArchiveState::Closed);
        TestFalse(TEXT("the record names an environment"), Record.EnvironmentLevel.IsEmpty());
        TestEqual(TEXT("the streamed environment package is the record's environment_level"), Environment, Record.EnvironmentLevel);
        TestEqual(TEXT("the streamed vehicle package is the record's vehicle_level"), Vehicle, Record.VehicleLevel);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] {
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([] { return PieWorldOf() == nullptr; }));
    return true;
}
#endif
