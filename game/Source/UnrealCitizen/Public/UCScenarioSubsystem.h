// WP-O1-4: runs UnrealCitizen's scenario (UCScenario.h) from its prepared record: the prepared environment and vehicle
// levels, the camera and where the player starts, the cargo setup and the music. A scenario that is not prepared (or
// whose preparation is stale) is refused: nothing loads, and the view says which prep command to run.
#pragma once
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "UCScenario.h"
#include "UCScenarioSubsystem.generated.h"

class USCViewerSubsystem;

UCLASS()
class UNREALCITIZEN_API UUCScenarioSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    /** None: no scenario asked for (the command line and the menus decide); Refused: not run (Problem says why and what
     *  to do); Loading: its levels stream in; Starting: the camera and the player start; Running; Failed: a level did
     *  not load (Problem). */
    enum class EState : uint8 { None, Refused, Loading, Starting, Running, Failed };
    static UUCScenarioSubsystem* Get(const UObject* WorldContext);
    static const TCHAR* StateName(EState State);
    /** The switch of a command line that names another scene than a scenario's (-SCLoad=, -SCEnvironment=, -SCPackage=,
     *  -SCCargoScenario=, -SCPlayerDemo=<entity>) or turns prepared levels off (-SCNoCooked); empty when none does. */
    static FString ConflictingSwitch(const TCHAR* CommandLine);
    /** The command line's automation puts the camera (-SCCamera=, -SCScript=, -SCPlayerDemo): the scenario then sets neither
     *  its camera nor its start, so the two never switch the view under each other (a route starts once a vehicle is in). */
    static bool AutomationOwnsCamera(const TCHAR* CommandLine);
    /** The cooked path (the record's definition copy and Problem(Shallow), no source definition read): a packaged game, or
     *  -ScenarioRecordOnly in an editor build (WP-F10 §4, the record-only startup test). */
    static bool RecordOnly(const TCHAR* CommandLine);
    /** The record a run reads: -ScenarioRecord=<path> in an editor build (a prep's candidate, WP-F10 §6 step 7), else
     *  FUCPrepared::File(Id). */
    static FString RecordPath(const TCHAR* CommandLine, const FString& Id);

    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    EState GetState() const { return State; }
    /** Tests: the Loading state's timeout in seconds (0: the default), as a load that does not finish in time. */
    static double LoadingSecondsForTests;
    const FString& GetId() const { return Id; }
    const FUCScenario& GetScenario() const { return Scenario; }
    const FUCPrepared& GetPrepared() const { return Prepared; }
    const FString& GetProblem() const { return Problem; }
    /** WP-F8 §8 (findings r9-3, r11-11): load placement Id's ship (its record vehicle and level) in place of the loaded one,
     *  for a gate that probes a placement the scenario does not spawn, while Running; once in, its placement binding
     *  (ASCVehicle::ScenarioPlacement) is set. False with Error when the record has no such placement or the load did not
     *  start. The pilot's placement is the loaded ship already (bound at load). */
    bool LoadPlacement(int32 PlacementId, FString& Error);

private:
    bool Tick(float DeltaSeconds);
    /** bClearScene: nothing loads instead (the environment the viewer restored, a cargo setting's ship); false when the
     *  command line names another scene, which then loads as without a scenario. */
    void Refuse(const FString& Why, bool bClearScene = true);
    void Fail(const FString& Why);
    void StepStart(USCViewerSubsystem& Viewer);
    void StepMusic();

    FTSTicker::FDelegateHandle TickHandle;
    EState State = EState::None;
    FString Id, Problem;
    FUCScenario Scenario; // the prepared definition (FUCPrepared::Definition)
    FUCPrepared Prepared;
    int32 PendingPlacement = INDEX_NONE; // LoadPlacement's, bound once its ship is in
    bool bVehicleRequested = false;
    /** WP-F9 §2.3: this run replaced the session by its bundle's (Loading waits for the background open). */
    bool bBundleSession = false;
    /** Review r5 #8: the run started on a session of this instance (its bundle's, or the legacy one): that session failing
     *  closed fails the run. */
    bool bSessionDependent = false;
    bool bCameraSet = false, bStartPlaced = false;
    double StartedAt = 0, LoadingSince = 0;
    /** World audio time (stops while the game is paused, not dilated) the scenario entered Starting: its prepared cargo
     *  boxes' deadline runs from there. */
    double CargoWaitSince = 0;
    /** The cargo setup's extra vehicles (WP-O1-4b-3c): the deadline runs from the last one placed (or the boxes' arrival). */
    double InstancesWaitSince = 0;
    int32 InstancesReadySeen = INDEX_NONE;
    bool bMusicPending = false;
    bool bCleanupPending = false; // failed: a vehicle still in the scene goes once nothing loads

public:
    /** GAME-1: a scenario belongs to the world it started in. What a tick does about it: Wait (no world that plays yet:
     *  nothing is requested), Bind (this world is the run's), Keep, Lost (the run's world was cleaned up or is no longer
     *  the game instance's: the run fails with "the world changed while the scenario ran"; it is not restarted). Only a
     *  run that is Loading, Starting or Running has a world to lose. */
    enum class EWorldStep : uint8 { Wait, Bind, Keep, Lost };
    static EWorldStep WorldStep(EState State, bool bBound, bool bLost, const UWorld* Run, const UWorld* Now, bool bNowPlays);
    /** The scenario's levels are still coming (Loading or Starting): what replaces or removes its ship now fails it, so the
     *  Garage refuses to place or store (GAME-3). */
    bool IsSceneLoading() const { return State == EState::Loading || State == EState::Starting; }
    /** The run's cargo setup (UUCSettings::ScenarioCargo*) is World's: this run holds it, is Loading, Starting or Running,
     *  and World is the world it is bound to. False after the run's world was cleaned up. */
    bool HandsCargoSetupTo(const UWorld* World) const;
    /** What the cargo subsystem of World is told before it reads the setup (it reads it once, on Handed or Refused):
     *  Handed (World is the run's; an unbound run binds World here, when World plays and is the game instance's world),
     *  NotYet (unbound, World not eligible yet: ask again), Refused (the run's world went, the run ended, or World is not
     *  its world: the game instance's next world does not apply the setup a second time). */
    enum class ECargoHandoff : uint8 { Handed, NotYet, Refused };
    ECargoHandoff ClaimCargoSetup(UWorld* World);
#if WITH_DEV_AUTOMATION_TESTS
    void SetStateForTest(EState InState) { State = InState; }
    /** As Initialize does once it has written the cargo setup. */
    void HoldCargoSetupForTest();
#endif

private:
    friend class FUCScenarioWorldTest;
    /** False: nothing more this tick (no world yet, or the run just failed for its world). */
    bool StepWorld(UWorld* World);
    void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
    /** The cargo setup lives on the UUCSettings class default object, which every game instance of the process shares (two
     *  PIE clients run one scenario each from the same record). This run lets go of it; the settings are cleared only when
     *  no other run still holds them (true: cleared). Moving the setup into the game instance is GAME-4. */
    bool ReleaseCargoSetup();
    /** ClaimCargoSetup with World's eligibility given (it plays, and is the game instance's world). */
    ECargoHandoff ClaimCargoSetup(UWorld* World, bool bEligible);
    TWeakObjectPtr<UWorld> RunWorld;
    bool bRunWorldBound = false, bRunWorldLost = false;
    FDelegateHandle WorldCleanupHandle;
};
