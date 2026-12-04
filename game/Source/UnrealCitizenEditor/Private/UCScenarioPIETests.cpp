// Cross-review rounds 2 and 3 of the game-stability PR (GAME-1): two PIE clients run the prepared scenario in one editor
// process; one client's world goes (it opens the map again) while the other is still loading. The scenario's cargo setup is
// on the UUCSettings class default object, which both share:
//   UnrealCitizen.Scenario.PIE.WorldCleanup  the first client's run fails with "the world changed while the scenario ran"
//       and its next world applies no cargo setup; the other client's setup stays, its run reaches Running, and every box
//       its record prepares is ready in that client's own cargo library from its prepared level. Skipped (with a note)
//       without -Scenario=c2_hangar. A step that times out, or a run refused or failed while the clients start, ends the
//       test there: the steps that depend on it do not run, and the play session ends through the one cleanup at the end.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Cargo/SCCargoSubsystem.h"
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
bool AnyPieWorld()
{
    for (const FWorldContext& C : GEngine->GetWorldContexts())
        if (C.WorldType == EWorldType::PIE && C.World()) return true;
    return false;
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

/** Counts the log lines the test judges by (any thread). */
struct FLineCounter : FOutputDevice
{
    std::atomic<int32> SetupsApplied{0}, ArchiveBoxes{0};
    virtual void Serialize(const TCHAR* V, ELogVerbosity::Type, const FName&) override
    {
        const FStringView Line(V);
        if (Line.Contains(TEXT("CARGO_SCENARIO loaded="))) ++SetupsApplied;
        if (Line.Contains(TEXT("CARGO_BOX_PACKAGE")) && Line.Contains(TEXT("ok=1 source=archive"))) ++ArchiveBoxes;
    }
    virtual bool CanBeUsedOnAnyThread() const override { return true; }
};

struct FRun
{
    TWeakObjectPtr<UGameInstance> Instance[2];
    TWeakObjectPtr<UWorld> First;
    FLineCounter Lines;
    FString OtherStateAtLoss;
    /** A step timed out, or the scenario could not run: the steps after it do not run (only the cleanup). */
    bool bAborted = false;
    ~FRun()
    {
        if (GLog) GLog->RemoveOutputDevice(&Lines); // also when the test ended early
    }
    UUCScenarioSubsystem* Scenario(int32 I) const { return Instance[I].IsValid() ? Instance[I]->GetSubsystem<UUCScenarioSubsystem>() : nullptr; }
};
using FRunRef = TSharedRef<FRun>;

/** Waits for Until (true: done); past TimeoutS the test fails and the steps after it are skipped. Skipped once aborted. */
void Step(FAutomationTestBase* Test, const FRunRef& R, const FString& What, double TimeoutS, TFunction<bool()> Until)
{
    const TSharedRef<double> Start = MakeShared<double>(-1.0);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, R, What, TimeoutS, Until, Start]() {
        if (R->bAborted) return true;
        if (*Start < 0) *Start = FPlatformTime::Seconds();
        if (Until()) return true;
        if (FPlatformTime::Seconds() - *Start > TimeoutS)
        {
            Test->AddError(FString::Printf(TEXT("timed out: %s (the steps after it are skipped)"), *What));
            R->bAborted = true;
            return true;
        }
        return false;
    }));
}
/** Runs F once, unless the test was aborted. */
void Do(const FRunRef& R, TFunction<void()> F)
{
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([R, F]() {
        if (!R->bAborted) F();
        return true;
    }));
}
/** The one teardown, always: the log counter goes, and the play session (if any) ends and is waited out. */
void Cleanup(FAutomationTestBase* Test, const FRunRef& R)
{
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([R]() {
        GLog->RemoveOutputDevice(&R->Lines);
        if (GEditor && (GEditor->IsPlaySessionInProgress() || GEditor->IsPlaySessionRequestQueued() || AnyPieWorld())) GEditor->RequestEndPlayMap();
        return true;
    }));
    const TSharedRef<double> Start = MakeShared<double>(-1.0);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, Start]() {
        if (*Start < 0) *Start = FPlatformTime::Seconds();
        if (!AnyPieWorld() && !(GEditor && GEditor->IsPlaySessionInProgress())) return true;
        if (FPlatformTime::Seconds() - *Start > 60)
        {
            Test->AddError(TEXT("the play session did not end within 60 s"));
            return true;
        }
        return false;
    }));
}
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
    const FRunRef R = MakeShared<FRun>();
    GLog->AddOutputDevice(&R->Lines);
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do(R, [] { StartPIE(2); });
    // Both clients' runs bound to their worlds and loading, each client's cargo having read the setup (the c2_hangar scene
    // takes tens of seconds to stream). A run refused or failed meanwhile (its record missing or stale) ends the test.
    Step(this, R, TEXT("both clients' scenarios loading in their worlds"), 300, [this, R] {
        const TArray<UWorld*> W = PieWorlds();
        for (UWorld* World : W)
            if (const UUCScenarioSubsystem* S = UUCScenarioSubsystem::Get(World);
                S && (S->GetState() == UUCScenarioSubsystem::EState::Refused || S->GetState() == UUCScenarioSubsystem::EState::Failed))
            {
                AddError(FString::Printf(TEXT("the scenario could not run in a client (%s: %s); the steps after it are skipped"),
                                         UUCScenarioSubsystem::StateName(S->GetState()), *S->GetProblem()));
                R->bAborted = true;
                return true;
            }
        if (W.Num() != 2) return false;
        for (int32 I = 0; I < 2; ++I)
        {
            const UUCScenarioSubsystem* S = UUCScenarioSubsystem::Get(W[I]);
            if (!S || S->GetState() != UUCScenarioSubsystem::EState::Loading || !S->HandsCargoSetupTo(W[I])) return false;
        }
        if (R->Lines.SetupsApplied.load() < 2) return false;
        for (int32 I = 0; I < 2; ++I) R->Instance[I] = W[I]->GetGameInstance();
        R->First = W[0];
        return true;
    });
    // The first client opens the map again: its world is cleaned up while the other client still loads.
    Do(R, [R] { GEngine->Exec(R->First.Get(), *FString::Printf(TEXT("open %s"), Map)); });
    Step(this, R, TEXT("the first client's run failed for its world"), 120, [R] {
        const UUCScenarioSubsystem* S = R->Scenario(0);
        if (!S || S->GetState() != UUCScenarioSubsystem::EState::Failed) return false;
        const UUCScenarioSubsystem* Other = R->Scenario(1);
        R->OtherStateAtLoss = Other ? UUCScenarioSubsystem::StateName(Other->GetState()) : TEXT("gone");
        return true;
    });
    Do(R, [this, R] {
        const UUCScenarioSubsystem* S = R->Scenario(0);
        TestEqual(TEXT("the first client's run failed with what happened"), S ? S->GetProblem() : FString(TEXT("(gone)")),
                  FString(TEXT("the world changed while the scenario ran")));
        TestTrue(FString::Printf(TEXT("the other client was still loading when it went (%s)"), *R->OtherStateAtLoss),
                 R->OtherStateAtLoss == TEXT("loading") || R->OtherStateAtLoss == TEXT("starting"));
        const UUCSettings* Settings = UUCSettings::Get();
        TestTrue(TEXT("the other client's cargo setup is still there"), !Settings->ScenarioCargoJson.IsEmpty() && !Settings->ScenarioCargoLevels.IsEmpty());
    });
    Step(this, R, TEXT("the other client's run running"), 900, [R] {
        const UUCScenarioSubsystem* S = R->Scenario(1);
        return !S || S->GetState() == UUCScenarioSubsystem::EState::Running || S->GetState() == UUCScenarioSubsystem::EState::Failed;
    });
    Do(R, [this, R] {
        const UUCScenarioSubsystem* S = R->Scenario(1);
        TestTrue(FString::Printf(TEXT("the other client's run is running (%s: %s)"), S ? UUCScenarioSubsystem::StateName(S->GetState()) : TEXT("gone"),
                                 S ? *S->GetProblem() : TEXT("")),
                 S && S->GetState() == UUCScenarioSubsystem::EState::Running);
        // Every box its record prepares, in that client's own cargo library, ready from its prepared level (not the archive,
        // not missing; the other client's boxes do not count here, cross-review round 3).
        UWorld* World = R->Instance[1].IsValid() ? R->Instance[1]->GetWorld() : nullptr;
        const USCCargoSubsystem* Cargo = USCCargoSubsystem::Get(World);
        TArray<FString> Expected;
        if (S) S->GetPrepared().CargoLevels.GetKeys(Expected);
        Expected.Sort();
        TestTrue(TEXT("the record prepares boxes"), Expected.Num() > 0);
        TestNotNull(TEXT("the other client's cargo"), Cargo);
        TArray<FString> Seen;
        for (const FString& Entity : Expected)
        {
            FString State = TEXT("not requested");
            bool bPrepared = false;
            if (Cargo) Cargo->DescribeBox(Entity, State, bPrepared);
            TestTrue(FString::Printf(TEXT("%s is ready from its prepared level in the other client (%s)"), *Entity, *State), bPrepared);
            Seen.Add(FString::Printf(TEXT("%s=%s%s"), *Entity, *State, bPrepared ? TEXT("/prepared") : TEXT("")));
        }
        TestEqual(TEXT("no box came from the archive"), R->Lines.ArchiveBoxes.load(), 0);
        TestEqual(TEXT("the cargo setup was applied once per client (not again in the first client's next world)"), R->Lines.SetupsApplied.load(), 2);
        AddInfo(FString::Printf(TEXT("UCSCENARIO_PIE world_cleanup other_at_loss=%s setups=%d archive_boxes=%d boxes=%s"), *R->OtherStateAtLoss,
                                R->Lines.SetupsApplied.load(), R->Lines.ArchiveBoxes.load(), *FString::Join(Seen, TEXT(","))));
    });
    Cleanup(this, R);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
