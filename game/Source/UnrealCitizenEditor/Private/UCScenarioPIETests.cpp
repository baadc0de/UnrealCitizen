// Cross-review round 2 of the game-stability PR (GAME-1): two PIE clients run the prepared scenario in one editor process;
// one client's world goes (it opens the map again) while the other is still loading. The scenario's cargo setup is on the
// UUCSettings class default object, which both share:
//   UnrealCitizen.Scenario.PIE.WorldCleanup  the first client's run fails with "the world changed while the scenario ran"
//       and its next world applies no cargo setup; the other client's setup stays, its run reaches Running, and none of its
//       prepared boxes comes from the archive. Skipped (with a note) without -Scenario=c2_hangar.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/OutputDevice.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationEditorCommon.h"
#include "UCScenarioSubsystem.h"
#include "UCSettings.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
const TCHAR* Map = TEXT("/Game/Maps/Viewer");

TArray<UWorld*> PieWorlds()
{
    TArray<UWorld*> Out;
    for (const FWorldContext& C : GEngine->GetWorldContexts())
        if (C.WorldType == EWorldType::PIE && C.World() && C.World()->HasBegunPlay()) Out.Add(C.World());
    return Out;
}
void StartPIE(int32 Clients)
{
    FRequestPlaySessionParams Params;
    Params.WorldType = EPlaySessionWorldType::PlayInEditor;
    Params.SessionDestination = EPlaySessionDestinationType::InProcess;
    ULevelEditorPlaySettings* Settings = NewObject<ULevelEditorPlaySettings>(GetTransientPackage());
    Settings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
    Settings->SetPlayNumberOfClients(Clients);
    Settings->SetRunUnderOneProcess(true);
    Settings->bLaunchSeparateServer = false;
    Params.EditorPlaySettings = Settings;
    GEditor->RequestPlaySession(Params);
}
void Step(FAutomationTestBase* Test, const FString& What, double TimeoutS, TFunction<bool()> Until)
{
    const TSharedRef<double> Start = MakeShared<double>(-1.0);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, What, TimeoutS, Until, Start]() {
        if (*Start < 0) *Start = FPlatformTime::Seconds();
        if (Until()) return true;
        if (FPlatformTime::Seconds() - *Start > TimeoutS)
        {
            Test->AddError(FString::Printf(TEXT("timed out: %s"), *What));
            return true;
        }
        return false;
    }));
}
void Do(TFunction<void()> F)
{
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([F]() {
        F();
        return true;
    }));
}

/** Counts the log lines the test judges by (any thread). */
struct FLineCounter : FOutputDevice
{
    std::atomic<int32> SetupsApplied{0}, ArchiveBoxes{0}, PreparedBoxes{0};
    virtual void Serialize(const TCHAR* V, ELogVerbosity::Type, const FName&) override
    {
        const FStringView Line(V);
        if (Line.Contains(TEXT("CARGO_SCENARIO loaded="))) ++SetupsApplied;
        if (Line.Contains(TEXT("CARGO_BOX_PACKAGE")) && Line.Contains(TEXT("ok=1 source=archive"))) ++ArchiveBoxes;
        if (Line.Contains(TEXT("CARGO_BOX_PACKAGE")) && Line.Contains(TEXT("ok=1 source=prepared"))) ++PreparedBoxes;
    }
    virtual bool CanBeUsedOnAnyThread() const override { return true; }
};

struct FRun
{
    TWeakObjectPtr<UGameInstance> Instance[2];
    TWeakObjectPtr<UWorld> First;
    FLineCounter Lines;
    FString OtherStateAtLoss;
    ~FRun()
    {
        if (GLog) GLog->RemoveOutputDevice(&Lines); // also when a step timed out
    }
    UUCScenarioSubsystem* Scenario(int32 I) const { return Instance[I].IsValid() ? Instance[I]->GetSubsystem<UUCScenarioSubsystem>() : nullptr; }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCScenarioPIEWorldCleanupTest, "UnrealCitizen.Scenario.PIE.WorldCleanup", Flags)
bool FUCScenarioPIEWorldCleanupTest::RunTest(const FString&)
{
    if (UUCSettings::Get()->ResolveScenario().IsEmpty())
    {
        AddInfo(TEXT("UCSCENARIO_PIE skipped: start the editor with -Scenario=c2_hangar"));
        return true;
    }
    AddExpectedError(TEXT("the world changed while the scenario ran"), EAutomationExpectedErrorFlags::Contains, 1);
    const TSharedRef<FRun> R = MakeShared<FRun>();
    GLog->AddOutputDevice(&R->Lines);
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(2); });
    // Both clients' runs bound to their worlds and loading (the c2_hangar scene takes tens of seconds to stream).
    Step(this, TEXT("both clients' scenarios loading in their worlds"), 300, [R] {
        const TArray<UWorld*> W = PieWorlds();
        if (W.Num() != 2) return false;
        for (int32 I = 0; I < 2; ++I)
        {
            const UUCScenarioSubsystem* S = UUCScenarioSubsystem::Get(W[I]);
            if (!S || S->GetState() != UUCScenarioSubsystem::EState::Loading || !S->HandsCargoSetupTo(W[I])) return false;
            R->Instance[I] = W[I]->GetGameInstance();
        }
        R->First = W[0];
        return R->Lines.SetupsApplied.load() >= 2; // each client's cargo has read the setup
    });
    // The first client opens the map again: its world is cleaned up while the other client still loads.
    Do([R] { GEngine->Exec(R->First.Get(), *FString::Printf(TEXT("open %s"), Map)); });
    Step(this, TEXT("the first client's run failed for its world"), 120, [R] {
        const UUCScenarioSubsystem* S = R->Scenario(0);
        if (!S || S->GetState() != UUCScenarioSubsystem::EState::Failed) return false;
        const UUCScenarioSubsystem* Other = R->Scenario(1);
        R->OtherStateAtLoss = Other ? UUCScenarioSubsystem::StateName(Other->GetState()) : TEXT("gone");
        return true;
    });
    Do([this, R] {
        TestEqual(TEXT("the first client's run failed with what happened"), R->Scenario(0)->GetProblem(), FString(TEXT("the world changed while the scenario ran")));
        TestTrue(FString::Printf(TEXT("the other client was still loading when it went (%s)"), *R->OtherStateAtLoss),
                 R->OtherStateAtLoss == TEXT("loading") || R->OtherStateAtLoss == TEXT("starting"));
        const UUCSettings* Settings = UUCSettings::Get();
        TestTrue(TEXT("the other client's cargo setup is still there"), !Settings->ScenarioCargoJson.IsEmpty() && !Settings->ScenarioCargoLevels.IsEmpty());
    });
    Step(this, TEXT("the other client's run running"), 900, [R] {
        const UUCScenarioSubsystem* S = R->Scenario(1);
        return !S || S->GetState() == UUCScenarioSubsystem::EState::Running || S->GetState() == UUCScenarioSubsystem::EState::Failed;
    });
    Do([this, R] {
        const UUCScenarioSubsystem* S = R->Scenario(1);
        TestTrue(FString::Printf(TEXT("the other client's run is running (%s: %s)"), S ? UUCScenarioSubsystem::StateName(S->GetState()) : TEXT("gone"),
                                 S ? *S->GetProblem() : TEXT("")),
                 S && S->GetState() == UUCScenarioSubsystem::EState::Running);
        // Its boxes came from their prepared levels (with the setup's levels gone, the run would wait for none and reach
        // Running without them, or take them from the archive). The first client's run failed while loading: in the default
        // order it streamed no box, so every prepared box counted is the other client's.
        TestTrue(FString::Printf(TEXT("the other client's boxes came from their prepared levels (%d)"), R->Lines.PreparedBoxes.load()),
                 R->Lines.PreparedBoxes.load() > 0);
        TestEqual(TEXT("no box came from the archive"), R->Lines.ArchiveBoxes.load(), 0);
        TestEqual(TEXT("the cargo setup was applied once per client (not again in the first client's next world)"), R->Lines.SetupsApplied.load(), 2);
        AddInfo(FString::Printf(TEXT("UCSCENARIO_PIE world_cleanup other_at_loss=%s setups=%d prepared_boxes=%d archive_boxes=%d"), *R->OtherStateAtLoss,
                                R->Lines.SetupsApplied.load(), R->Lines.PreparedBoxes.load(), R->Lines.ArchiveBoxes.load()));
        GLog->RemoveOutputDevice(&R->Lines);
        GEditor->RequestEndPlayMap();
    });
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
