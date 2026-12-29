// UUCScenarioSubsystem (UCScenarioSubsystem.h): a scenario run from its prepared record.
#include "UCScenarioSubsystem.h"
#include "SCFirstPersonCharacter.h"
#include "SCMusicSubsystem.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "SCGrants.h"
#include "UCSettings.h"
#include "Sim/UCSimSubsystem.h"
#include "Cargo/SCCargoSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCScenario, Log, All);

namespace
{
// How long the run tries to put the player at the scenario's start (first person and the teleport destinations appear
// once the levels' collision and the hangar's standing places are ready).
constexpr double StartPlacementSeconds = 20.0;
/** How long a scenario waits for its prepared cargo boxes once its levels are in (streamed levels, a few seconds each; a
 *  runtime constant, not game data): past it the scenario fails. */
constexpr double PreparedCargoSeconds = 120.0;
// How long the prepared levels may take to stream in before the run fails (an extra-large hangar streams in well under a
// minute from a local disk).
constexpr double LoadingSeconds = 600.0;
/** The runs that hold the shared cargo setup (UUCSettings' class default object; game thread): ReleaseCargoSetup. */
TSet<const UUCScenarioSubsystem*> GCargoSetupHolders;
} // namespace

UUCScenarioSubsystem* UUCScenarioSubsystem::Get(const UObject* WorldContext)
{
    const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
    return Instance ? Instance->GetSubsystem<UUCScenarioSubsystem>() : nullptr;
}

const TCHAR* UUCScenarioSubsystem::StateName(EState InState)
{
    switch (InState)
    {
    case EState::None: return TEXT("none");
    case EState::Refused: return TEXT("refused");
    case EState::Loading: return TEXT("loading");
    case EState::Starting: return TEXT("starting");
    case EState::Running: return TEXT("running");
    case EState::Failed: return TEXT("failed");
    }
    return TEXT("none");
}

FString UUCScenarioSubsystem::ConflictingSwitch(const TCHAR* CommandLine)
{
    FString Ignored;
    // The player body is the scenario's (its definition's "player", prepared): the switches that pick another one conflict too.
    for (const TCHAR* Switch : {TEXT("SCLoad="), TEXT("SCEnvironment="), TEXT("SCPackage="), TEXT("SCCargoScenario="), TEXT("SCPlayerDemo="),
                                TEXT("SCPlayerPackage="), TEXT("SCPlayerGender="), TEXT("SCPlayerLoadout="), TEXT("SCPlayerWeapons="),
                                TEXT("SCPlayerSpares=")})
        if (FParse::Value(CommandLine, Switch, Ignored)) return TEXT("-") + FString(Switch).LeftChop(1);
    if (FParse::Param(CommandLine, TEXT("SCNoCooked"))) return TEXT("-SCNoCooked");
    return FString();
}

bool UUCScenarioSubsystem::AutomationOwnsCamera(const TCHAR* CommandLine)
{
    FString Ignored;
    return FParse::Value(CommandLine, TEXT("SCCamera="), Ignored) || FParse::Value(CommandLine, TEXT("SCScript="), Ignored) ||
           FParse::Param(CommandLine, TEXT("SCPlayerDemo"));
}

bool UUCScenarioSubsystem::RecordOnly(const TCHAR* CommandLine)
{
    if (FPlatformProperties::RequiresCookedData()) return true;
#if WITH_EDITOR
    return FParse::Param(CommandLine, TEXT("ScenarioRecordOnly"));
#else
    return false;
#endif
}

FString UUCScenarioSubsystem::RecordPath(const TCHAR* CommandLine, const FString& InId)
{
#if WITH_EDITOR
    FString Path;
    if (FParse::Value(CommandLine, TEXT("ScenarioRecord="), Path) && !Path.IsEmpty()) return FPaths::ConvertRelativePathToFull(Path);
#endif
    return FUCPrepared::File(InId);
}

bool UUCScenarioSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    return !IsRunningCommandlet(); // the prep step's headless viewer runs no scenario
}

double UUCScenarioSubsystem::LoadingSecondsForTests = 0;

void UUCScenarioSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    USCViewerSubsystem* Viewer = Collection.InitializeDependency<USCViewerSubsystem>();
    // WP-F9 §2.2: the instance's session is opened first (the scenario replaces it with its bundle's).
    // Review r3 #8: the session failing closed fails the scenario running on it.
    if (UUCSimSubsystem* SimDep = Collection.InitializeDependency<UUCSimSubsystem>())
    {
        SimDep->OnSessionFailed().AddWeakLambda(this, [this](UUCSimSubsystem& S) {
            if (bSessionDependent && (State == EState::Loading || State == EState::Starting || State == EState::Running))
                Fail(FString::Printf(TEXT("its simulation session failed closed: %s"), *S.FailureReason()));
        });
        // Review r4 #2: its bundle open refused — the first, or a restart's replacement (the old session already closed).
        SimDep->OnOpenRefused().AddWeakLambda(this, [this](UUCSimSubsystem& S) {
            if (bBundleSession && (State == EState::Loading || State == EState::Starting || State == EState::Running))
                Fail(FString::Printf(TEXT("the bundle session did not open: %s %s"), UCSim::CodeName(S.LastOpenCode()), *S.LastOpenError()));
        });
    }
    Id = UUCSettings::Get()->ResolveScenario();
    if (Id.IsEmpty() || !Viewer) return;
    TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UUCScenarioSubsystem::Tick));
    // A scenario puts its own scene in the world from its prepared levels: with a switch that names another scene (or turns
    // prepared levels off) it does not run (not mixed in), and the switches act as they do without a scenario.
    if (const FString Switch = ConflictingSwitch(FCommandLine::Get()); !Switch.IsEmpty())
        return Refuse(FString::Printf(TEXT("-Scenario=%s runs alone from its prepared levels: drop %s"), *Id, *Switch), false);
    // WP-F10 §4, §6 step 7 (editor builds only): -ScenarioRecord=<path> reads that record (a prep's candidate) instead of
    // SCPrepared/<id>.json; -ScenarioRecordOnly takes the cooked path (the record's definition copy, Problem(Shallow), no
    // source definition read) as a packaged game does.
    const bool bRecordOnly = RecordOnly(FCommandLine::Get());
    const FString RecordFile = RecordPath(FCommandLine::Get(), Id);
    // The definition on disk, when there is one (not in a packaged game): its title names a refused run, and a change since
    // prep makes the record stale.
    FUCScenario Source;
    FString Error, SourceError;
    const bool bSource = !bRecordOnly && FUCScenario::Load(Id, Source, SourceError);
    if (bSource) Scenario.Title = Source.Title;
    // Only a packaged game (or the record-only test) runs without its definition (Config/Scenarios is not staged); anywhere
    // else a definition that is missing or does not read is refused, as packaging refuses it.
    else if (!bRecordOnly && (!FPlatformProperties::RequiresCookedData() || FUCScenario::Exists(Id)))
        return Refuse(SourceError + TEXT(": fix the definition, then run ") + FUCPrepared::PrepareCommand(Id));
    if (!FUCPrepared::LoadFrom(Id, RecordFile, Prepared, Error)) return Refuse(Error);
    if (bRecordOnly || RecordFile != FUCPrepared::File(Id))
        UE_LOG(LogUCScenario, Display, TEXT("SCENARIO record=%s record_only=%d"), *RecordFile, bRecordOnly);
    if (const FString Why = Prepared.Problem(bSource ? &Source : nullptr); !Why.IsEmpty()) return Refuse(Why);
    if (!FUCScenario::Parse(Id, Prepared.Definition, Prepared.CargoDefinition, Scenario, Error))
        return Refuse(FString::Printf(TEXT("scenario %s: the prepared definition does not read (%s): run %s"), *Id, *Error, *FUCPrepared::PrepareCommand(Id)));
    // WP-F9 §2.2, §2.3: a record with a bundle replaces the legacy session by one created from it (strict when bound), off
    // the game thread, before any ship is placed; the scenario stays Loading meanwhile. -UCSessionMode=Legacy (a test
    // fixture) keeps the legacy session. A library without F9's features refuses the scenario ("library too old").
    if (UUCSimSubsystem* Sim = GetGameInstance()->GetSubsystem<UUCSimSubsystem>(); Sim && Prepared.Bundle.IsSet() && !UUCSimSubsystem::LegacyFixture())
    {
        FString OpenError;
        const FString Pack = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), Prepared.Bundle->Pack));
        bool bOpening = false;
        {
            UUCSimSubsystem::FLifecycleEntry Entry(*Sim, UUCSimSubsystem::FLifecycleKey(), TEXT("scenario")); // review r9 (S1): an allowed caller
            bOpening = Sim->OpenBundle(Pack, Prepared.Bundle->Digest, OpenError);
        }
        if (!bOpening) return Refuse(FString::Printf(TEXT("the scenario's bundle session: %s"), *OpenError));
        bBundleSession = true;
    }
    // Review r5 #8: the run depends on the session it starts on, a legacy one included (a record without a bundle, the
    // -UCSessionMode=Legacy fixture): that session failing closed fails the run.
    if (const UUCSimSubsystem* Sim = GetGameInstance()->GetSubsystem<UUCSimSubsystem>(); bBundleSession || (Sim && Sim->HasSession())) bSessionDependent = true;
    // The cargo setup comes from the record, and the scenario owns the scene (the cargo subsystem loads nothing itself).
    UUCSettings* Settings = UUCSettings::Get();
    Settings->bScenarioOwnsScene = true;
    Settings->ScenarioCargoName = Scenario.Cargo;
    Settings->ScenarioCargoJson = Scenario.CargoJson;
    Settings->ScenarioVehicle = Scenario.Vehicle;
    Settings->ScenarioCargoLevels = Prepared.CargoLevels;
    Settings->ScenarioObstacleLevels = Prepared.ObstacleLevels;
    Settings->ScenarioTractorRecordJson = Prepared.TractorRecordJson;
    Settings->ScenarioCargoFxJson = Prepared.CargoFxJson;
    GCargoSetupHolders.Add(this);
    // The player body from its prepared level (WP-O1-4b-2), streamed with the vehicle's.
    Viewer->SetPreparedPlayerLevel(Prepared.PlayerLevel);
    // Its seat and ladder clips, read for that body at prep (WP-O1-4b-2b).
    Viewer->SetPreparedTraversalClips(Prepared.TraversalClips);
    // The environment before anything else is requested (it replaces a saved choice the viewer restored at start).
    Viewer->SetEnvironment(Scenario.Environment.IsEmpty() ? FString(TEXT("none")) : Scenario.Environment);
    State = EState::Loading;
    LoadingSince = FPlatformTime::Seconds();
    WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &UUCScenarioSubsystem::OnWorldCleanup); // GAME-1
    UE_LOG(LogUCScenario, Display, TEXT("SCENARIO start id=%s title=\"%s\" vehicle=%s level=%s player=%s environment=%s cargo=%s music=%s camera=%s start=\"%s\" prepared=%s archive=%s"),
           *Id, *Scenario.Title, *Scenario.Vehicle, *Prepared.VehicleLevel, *Prepared.PlayerLevel, Prepared.EnvironmentLevel.IsEmpty() ? TEXT("none") : *Prepared.EnvironmentLevel,
           Scenario.Cargo.IsEmpty() ? TEXT("none") : *Scenario.Cargo, Scenario.Music.IsEmpty() ? TEXT("none") : *Scenario.Music, *Scenario.Camera,
           *Scenario.Start, *Prepared.PreparedAt, *Prepared.Archive);
}

void UUCScenarioSubsystem::Deinitialize()
{
    FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
    FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
    // Another game instance's run still uses the shared settings (a PIE client ending while another one plays): kept.
    if (ReleaseCargoSetup())
    {
        UUCSettings* Settings = UUCSettings::Get();
        Settings->bScenarioOwnsScene = false;
        Settings->ScenarioCargoName.Reset();
        Settings->ScenarioVehicle.Reset();
        Settings->ScenarioCargoProblem.Reset();
    }
    Super::Deinitialize();
}

void UUCScenarioSubsystem::Refuse(const FString& Why, bool bClearScene)
{
    State = EState::Refused;
    Problem = Why;
    UE_LOG(LogUCScenario, Error, TEXT("SCENARIO_REFUSED id=%s %s"), *Id, *Why);
    if (!bClearScene) return;
    // Nothing loads instead: not the environment the viewer restored at start, nor a ship a cargo setting names.
    UUCSettings::Get()->bScenarioOwnsScene = true;
    if (USCViewerSubsystem* Viewer = GetGameInstance() ? GetGameInstance()->GetSubsystem<USCViewerSubsystem>() : nullptr)
    {
        Viewer->SetEnvironment(TEXT("none"));
        Viewer->CancelPendingScript(/*bSceneGoing=*/false, /*bFinal=*/true); // no ship comes: a -SCScript route does not run against one loaded later
    }
}

void UUCScenarioSubsystem::Fail(const FString& Why)
{
    State = EState::Failed;
    Problem = Why;
    // The run's bundle session is the run's (review r4 #1): it ends with it — closed with its placements and handles, an
    // open still in flight never adopted (review r3 #8) — and the instance returns to the legacy session.
    if (bBundleSession)
        if (UUCSimSubsystem* Sim = GetGameInstance()->GetSubsystem<UUCSimSubsystem>())
        {
            // Review r9 (S1): the scenario is an allowed caller (Fail runs from its tick and its two session handlers).
            UUCSimSubsystem::FLifecycleEntry Entry(*Sim, UUCSimSubsystem::FLifecycleKey(), TEXT("scenario"));
            Sim->EndBundle(FString::Printf(TEXT("scenario %s failed: %s"), *Id, *Why));
        }
    // A -SCScript route waiting for the scenario's ship does not run against one loaded later (the scenario's own ship,
    // loaded or loading, goes with it).
    if (USCViewerSubsystem* Viewer = GetGameInstance() ? GetGameInstance()->GetSubsystem<USCViewerSubsystem>() : nullptr)
        Viewer->CancelPendingScript(/*bSceneGoing=*/true, /*bFinal=*/true);
    // What the run started stops and goes: a level still streaming, the environment, the player body and the cargo setup not
    // applied yet (this instance's cargo no longer gets it: HandsCargoSetupTo; the shared settings go with the last run).
    ReleaseCargoSetup();
    UUCSettings::Get()->ScenarioCargoProblem.Reset();
    if (USCCargoSubsystem* Cargo = USCCargoSubsystem::Get(GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr)) Cargo->DropScenario();
    if (USCViewerSubsystem* Viewer = GetGameInstance() ? GetGameInstance()->GetSubsystem<USCViewerSubsystem>() : nullptr)
    {
        // The prepared body goes too, streaming or ready (a later first person exports one from the archive, as without a
        // scenario).
        Viewer->ReleasePreparedPlayerKit();
        Viewer->SetPreparedPlayerLevel(FString());
        Viewer->SetPreparedTraversalClips(FString());
        Viewer->CancelLoad();
        // A vehicle that loaded (another one in its place) goes once nothing loads; a load being cancelled finishes first
        // (Tick, state Failed).
        bCleanupPending = true;
        if (Viewer->IsSpace()) Viewer->SetSpace(false); // a cargo setup in space took the world there: the map's hangar and gravity return
        Viewer->SetEnvironment(TEXT("none"));
    }
    UE_LOG(LogUCScenario, Error, TEXT("SCENARIO_FAILED id=%s %s"), *Id, *Why);
}

bool UUCScenarioSubsystem::Tick(float)
{
    USCViewerSubsystem* Viewer = GetGameInstance() ? GetGameInstance()->GetSubsystem<USCViewerSubsystem>() : nullptr;
    if (!Viewer || !GetGameInstance()->GetWorld()) return true;
    // A scenario belongs to the world it started in (GAME-1): bound once that world plays, failed when it is gone.
    if (!StepWorld(GetGameInstance()->GetWorld())) return true;
    // A prepared cargo box that did not load (WP-O1-4b-3): the scenario does not run short of its stock.
    if ((State == EState::Loading || State == EState::Starting || State == EState::Running) && !UUCSettings::Get()->ScenarioCargoProblem.IsEmpty())
    {
        // The problem says what to do (a box level that does not hold a usable box: prepare again; a part this build
        // cannot provide: none).
        Fail(FString(UUCSettings::Get()->ScenarioCargoProblem)); // a copy: Fail resets the setting before it logs
        return true;
    }
    switch (State)
    {
    case EState::Loading:
        if (const double Limit = LoadingSecondsForTests > 0 ? LoadingSecondsForTests : LoadingSeconds; FPlatformTime::Seconds() - LoadingSince > Limit)
        {
            Fail(FString::Printf(TEXT("the prepared levels did not load within %.0f s"), Limit));
            return true;
        }
        // WP-F9 §2.3: no ship is placed before the bundle session is in; a refused open refuses the run with its code.
        if (bBundleSession)
        {
            const UUCSimSubsystem* Sim = GetGameInstance()->GetSubsystem<UUCSimSubsystem>();
            if (Sim && Sim->IsOpening()) return true;
            if (!Sim || !Sim->HasSession() || !Sim->IsBundle())
            {
                Fail(FString::Printf(TEXT("the bundle session did not open: %s %s"), Sim ? UCSim::CodeName(Sim->LastOpenCode()) : TEXT("no simulation"),
                                     Sim ? *Sim->LastOpenError() : TEXT("")));
                return true;
            }
        }
        // The environment streams first (a load waits for it: IsBusy), then the vehicle's prepared level.
        if (!bVehicleRequested)
        {
            // (Under -SCParallelStart the prepared environment, ship and body levels stream together instead, VIEW-5: the
            // viewer adopts the ship after the environment is placed, and an import or export still excludes the load.)
            if (Viewer->IsBusyForPreparedLoad()) return true;
            // The default order: the environment is in before the ship is asked for; one that did not come fails here.
            if (!USCViewerSubsystem::StreamsPreparedTogether() && !Prepared.EnvironmentLevel.IsEmpty() && !Viewer->GetEnvironment())
            {
                Fail(FString::Printf(TEXT("the environment level %s did not load"), *Prepared.EnvironmentLevel));
                return true;
            }
            // WP-N5b: the scenario's ship is the player's fleet ship: its persistent identity (the same in every game
            // instance) goes with this vehicle load request only.
            bVehicleRequested = Viewer->LoadPreparedEntity(Scenario.Vehicle, Prepared.VehicleLevel, SCGrants::FleetShipId(TEXT("you"), Scenario.Vehicle));
            if (!bVehicleRequested) Fail(FString::Printf(TEXT("the vehicle level %s did not start loading"), *Prepared.VehicleLevel));
            // The player body's level streams alongside the vehicle's (WP-O1-4b-2): first person attaches it once it is in.
            else Viewer->RequestPlayerKit();
            return true;
        }
        if (Viewer->GetLoadPhase() == ESCLoadPhase::Failed || Viewer->GetLoadPhase() == ESCLoadPhase::Cancelled)
        {
            Fail(FString::Printf(TEXT("the vehicle level %s did not load: %s"), *Prepared.VehicleLevel, *Viewer->GetLastReport().Error));
            return true;
        }
        if (Viewer->GetLoadPhase() != ESCLoadPhase::Succeeded || Viewer->IsBusy()) return true;
        // An environment that streamed beside the ship (-SCParallelStart) and did not come fails the run here.
        if (!Prepared.EnvironmentLevel.IsEmpty() && !Viewer->GetEnvironment())
        {
            Fail(FString::Printf(TEXT("the environment level %s did not load"), *Prepared.EnvironmentLevel));
            return true;
        }
        if (!Viewer->GetLoadedEntity().Equals(Scenario.Vehicle, ESearchCase::IgnoreCase)) // something else loaded over it
        {
            Fail(FString::Printf(TEXT("another vehicle (%s) loaded instead of %s"), *Viewer->GetLoadedEntity(), *Scenario.Vehicle));
            return true;
        }
        State = EState::Starting;
        StartedAt = FPlatformTime::Seconds();
        CargoWaitSince = GetGameInstance()->GetWorld()->GetAudioTimeSeconds(); // the boxes' deadline runs from here
        InstancesReadySeen = INDEX_NONE;
        // WP-F8 §8 (finding r11-11): the placement binding — the pilot's placement id on the ship loaded for it.
        if (ASCVehicle* Ship = Viewer->GetVehicle(); Ship && Prepared.Placements.Num() > 0)
            if (const FUCPrepared::FPlacementEntry* Pilot = Prepared.Placements.FindByPredicate([](const FUCPrepared::FPlacementEntry& P) { return P.bPilot; }))
                Ship->ScenarioPlacement = Pilot->Id;
        UE_LOG(LogUCScenario, Display, TEXT("SCENARIO loaded id=%s vehicle=%s environment=%s"), *Id, *Viewer->GetLoadedEntity(),
               Viewer->GetEnvironment() ? *Viewer->GetEnvironment()->GetName() : TEXT("none"));
        return true;
    case EState::Starting:
        StepStart(*Viewer);
        return true;
    case EState::Running:
        // WP-F8 §8: a placement LoadPlacement asked for, bound once its ship is in.
        if (PendingPlacement != INDEX_NONE && Viewer->GetLoadPhase() == ESCLoadPhase::Succeeded && !Viewer->IsBusy())
        {
            const FUCPrepared::FPlacementEntry& P = Prepared.Placements[PendingPlacement];
            ASCVehicle* Ship = Viewer->GetVehicle();
            if (Ship && Viewer->GetLoadedEntity().Equals(P.Vehicle, ESearchCase::IgnoreCase) && Viewer->GetLoadedShipLevel() == Prepared.Vehicles[P.VehicleIndex].Level)
            {
                Ship->ScenarioPlacement = P.Id;
                UE_LOG(LogUCScenario, Display, TEXT("SCENARIO placement %d bound vehicle=%s"), P.Id, *P.Vehicle);
                PendingPlacement = INDEX_NONE;
            }
        }
        StepMusic();
        return true;
    case EState::Failed:
        if (bCleanupPending && !Viewer->IsBusy())
        {
            bCleanupPending = false;
            if (Viewer->GetVehicle()) Viewer->Unload();
        }
        return true;
    default:
        return true;
    }
}

void UUCScenarioSubsystem::StepStart(USCViewerSubsystem& Viewer)
{
    if (!bCameraSet && AutomationOwnsCamera(FCommandLine::Get()))
    {
        bCameraSet = bStartPlaced = true;
        UE_LOG(LogUCScenario, Display, TEXT("SCENARIO camera and start left to the command line's automation (-SCCamera, -SCScript, -SCPlayerDemo)"));
    }
    const bool bFirst = Scenario.Camera == TEXT("first");
    const bool bTimedOut = FPlatformTime::Seconds() - StartedAt > StartPlacementSeconds;
    if (!bCameraSet)
    {
        const ESCCameraMode Mode = bFirst ? ESCCameraMode::FirstPerson : Scenario.Camera == TEXT("fly") ? ESCCameraMode::Fly : ESCCameraMode::Orbit;
        bCameraSet = Viewer.SetCameraMode(Mode) && (!bFirst || Viewer.GetFirstPerson());
        if (!bCameraSet && !bTimedOut) return; // first person waits for the vehicle's collision
        if (!bCameraSet) UE_LOG(LogUCScenario, Warning, TEXT("SCENARIO camera %s did not take"), *Scenario.Camera);
        bCameraSet = true; // taken, or given up on: not tried again while the cargo is still coming
    }
    ASCFirstPersonCharacter* Character = bFirst ? Viewer.GetFirstPerson() : nullptr;
    if (!bStartPlaced && Character && !Scenario.Start.IsEmpty())
    {
        const TArray<FSCTeleportRow> Rows = Character->TeleportRows();
        for (int32 Row = 0; Row < Rows.Num(); ++Row)
            if (Character->DestinationLabel(Rows[Row]).Contains(Scenario.Start) && Character->TeleportToRow(Row))
            {
                bStartPlaced = true;
                UE_LOG(LogUCScenario, Display, TEXT("SCENARIO start_at=\"%s\" (\"%s\")"), *Character->DestinationLabel(Rows[Row]), *Scenario.Start);
                break;
            }
        if (!bStartPlaced && !bTimedOut) return; // the destinations list once the hangar's standing places are checked
        if (!bStartPlaced)
        {
            TArray<FString> Labels;
            for (const FSCTeleportRow& Row : Rows) Labels.Add(Character->DestinationLabel(Row));
            UE_LOG(LogUCScenario, Warning, TEXT("SCENARIO start \"%s\" names no teleport destination (%s): the default start"), *Scenario.Start,
                   *FString::Join(Labels, TEXT(", ")));
            bStartPlaced = true; // the default start stays: not tried again while the cargo is still coming
        }
    }
    // Placement ends at its timeout whatever the view (no first-person character now: none later either).
    if (bTimedOut) bStartPlaced = true;
    // Running means the scene is in: the prepared cargo boxes too (their templates; a box that fails fails the scenario, and
    // so does one that has not come within PreparedCargoSeconds). Independent of the camera's placement timeout.
    // Counted in the world's audio time: a pause stops the box streaming and the deadline alike, and a time dilation
    // (slomo) does not shorten it.
    UWorld* World = GetGameInstance()->GetWorld();
    // Its ship unloaded or replaced while starting: what waits for it (the cargo setup's extra ships) never comes. A ship
    // load in flight (another ship replacing it) is waited out first.
    if (Viewer.IsShipLoading()) return;
    if (!Viewer.GetLoadedEntity().Equals(Scenario.Vehicle, ESearchCase::IgnoreCase) || Viewer.GetLoadedShipLevel() != Prepared.VehicleLevel)
    {
        Fail(TEXT("the scenario's ship (its prepared level) was unloaded or replaced while it started"));
        return;
    }
    const USCCargoSubsystem* Cargo = USCCargoSubsystem::Get(World);
    if (Cargo && !Cargo->ArePreparedBoxesReady())
    {
        if (World->GetAudioTimeSeconds() - CargoWaitSince > PreparedCargoSeconds)
            Fail(FString::Printf(TEXT("the prepared cargo boxes did not come within %.0f s"), PreparedCargoSeconds));
        return;
    }
    // And its cargo setup's extra ships and obstacles placed (WP-O1-4b-3c; one that fails fails the scenario): they come one
    // at a time, behind any other vehicle request, so the deadline runs only while one of them is loading, from its start.
    int32 Ready = 0;
    if (bool bLoading = false; Cargo && !Cargo->ArePreparedInstancesReady(&Ready, &bLoading))
    {
        const double Now = World->GetAudioTimeSeconds();
        if (!bLoading || Ready != InstancesReadySeen)
        {
            InstancesReadySeen = Ready;
            InstancesWaitSince = Now;
        }
        if (Now - InstancesWaitSince > PreparedCargoSeconds)
            Fail(FString::Printf(TEXT("a cargo setup's extra vehicle did not come within %.0f s"), PreparedCargoSeconds));
        return;
    }
    bMusicPending = !Scenario.Music.IsEmpty();
    if (USCMusicSubsystem* Music = bMusicPending ? USCMusicSubsystem::Get(GetGameInstance()->GetWorld()) : nullptr)
    {
        Music->SetPrepared(Prepared.MusicCatalogueJson, Prepared.MusicWaves); // WP-O1-4b-3c
        // A prepared cue plays from its wave (StepMusic): the archive's library only when the scenario's cue is not prepared.
        const FString Cue = FUCPrepared::ResolveMusicCue(Prepared.MusicCatalogueJson, Scenario.Music);
        if (Cue.IsEmpty() || !Prepared.MusicWaves.Contains(Cue)) Music->RequestCatalogue();
    }
    State = EState::Running;
    UE_LOG(LogUCScenario, Display, TEXT("SCENARIO running id=%s camera=%d seconds=%.1f"), *Id, int32(Viewer.GetCameraMode()), FPlatformTime::Seconds() - StartedAt);
}

void UUCScenarioSubsystem::StepMusic()
{
    if (!bMusicPending) return;
    USCMusicSubsystem* Music = USCMusicSubsystem::Get(GetGameInstance()->GetWorld());
    if (!Music) return;
    // Its prepared cue (resolved in the catalogue kept at prep): played from its wave, whatever the archive has now.
    if (const FString Cue = FUCPrepared::ResolveMusicCue(Prepared.MusicCatalogueJson, Scenario.Music);
        !Cue.IsEmpty() && Prepared.MusicWaves.Contains(Cue))
    {
        bMusicPending = false;
        if (Music->Play(Cue))
        {
            UE_LOG(LogUCScenario, Display, TEXT("SCENARIO music id=%s prepared"), *Cue);
        }
        else
        {
            UE_LOG(LogUCScenario, Warning, TEXT("SCENARIO music %s: the prepared cue %s does not play"), *Scenario.Music, *Cue);
        }
        return;
    }
    if (!Music->GetError().IsEmpty() && !Music->HasCatalogue())
    {
        bMusicPending = false;
        UE_LOG(LogUCScenario, Warning, TEXT("SCENARIO music %s: %s"), *Scenario.Music, *Music->GetError().ToString());
        return;
    }
    if (!Music->HasCatalogue()) return;
    bMusicPending = false;
    const FSCMusicCue* Cue = Music->GetCues().FindByPredicate([this](const FSCMusicCue& C) {
        return C.Id == Scenario.Music || C.Title.Equals(Scenario.Music, ESearchCase::IgnoreCase);
    });
    if (Cue && Music->Play(Cue->Id))
    {
        UE_LOG(LogUCScenario, Display, TEXT("SCENARIO music id=%s title=\"%s\""), *Cue->Id, *Cue->Title);
    }
    else
    {
        UE_LOG(LogUCScenario, Warning, TEXT("SCENARIO music %s names no soundtrack cue (%d in the catalogue)"), *Scenario.Music, Music->GetCues().Num());
    }
}

bool UUCScenarioSubsystem::LoadPlacement(int32 PlacementId, FString& Error)
{
    USCViewerSubsystem* Viewer = GetGameInstance() ? GetGameInstance()->GetSubsystem<USCViewerSubsystem>() : nullptr;
    if (State != EState::Running || !Viewer)
    {
        Error = TEXT("the scenario is not running");
        return false;
    }
    if (!Prepared.Placements.IsValidIndex(PlacementId) || Prepared.Placements[PlacementId].Id != PlacementId ||
        !Prepared.Vehicles.IsValidIndex(Prepared.Placements[PlacementId].VehicleIndex))
    {
        Error = FString::Printf(TEXT("the record has no placement %d"), PlacementId);
        return false;
    }
    const FUCPrepared::FPlacementEntry& P = Prepared.Placements[PlacementId];
    if (ASCVehicle* Ship = Viewer->GetVehicle()) Ship->ScenarioPlacement = INDEX_NONE; // the replaced ship's binding goes with it
    if (!Viewer->LoadPreparedEntity(P.Vehicle, Prepared.Vehicles[P.VehicleIndex].Level))
    {
        Error = FString::Printf(TEXT("the level %s of placement %d did not start loading"), *Prepared.Vehicles[P.VehicleIndex].Level, PlacementId);
        return false;
    }
    PendingPlacement = PlacementId;
    return true;
}

// ---------------------------------------------------------------- the run's world (GAME-1)

UUCScenarioSubsystem::EWorldStep UUCScenarioSubsystem::WorldStep(EState InState, bool bBound, bool bLost, const UWorld* Run, const UWorld* Now, bool bNowPlays)
{
    if (InState != EState::Loading && InState != EState::Starting && InState != EState::Running) return EWorldStep::Keep; // nothing of a run to lose
    if (!bBound) return Now && bNowPlays ? EWorldStep::Bind : EWorldStep::Wait;
    return bLost || Run != Now ? EWorldStep::Lost : EWorldStep::Keep;
}

bool UUCScenarioSubsystem::StepWorld(UWorld* World)
{
    switch (WorldStep(State, bRunWorldBound, bRunWorldLost, RunWorld.Get(), World, World && World->HasBegunPlay()))
    {
    case EWorldStep::Wait: return false; // the engine's placeholder world, or one that has not begun play: nothing is requested in it
    case EWorldStep::Bind:
        RunWorld = World;
        bRunWorldBound = true;
        return true;
    case EWorldStep::Lost:
        // Not restarted in the new world (docs/work-packages/WP-O1-unrealcitizen-split.md): the run fails with what happened,
        // not with the reason of whichever check would trip first on the new world's empty scene.
        Fail(TEXT("the world changed while the scenario ran"));
        return false;
    default: return true;
    }
}

void UUCScenarioSubsystem::OnWorldCleanup(UWorld* World, bool, bool)
{
    if (!bRunWorldBound || bRunWorldLost || !World || World != RunWorld.Get()) return;
    if (State != EState::Loading && State != EState::Starting && State != EState::Running) return;
    bRunWorldLost = true;
    // The cargo setup is applied once per run, not once per world: the next world's cargo subsystem is not handed it
    // (HandsCargoSetupTo; the scenario still owns the scene, so it loads nothing of its own either). The shared settings
    // stay while another game instance's run holds them (cross-review round 2). The run fails on its next tick
    // (StepWorld), once the viewer accepts requests again.
    ReleaseCargoSetup();
    UE_LOG(LogUCScenario, Display, TEXT("SCENARIO world_lost id=%s state=%s world=%s"), *Id, StateName(State), *World->GetName());
}

bool UUCScenarioSubsystem::ReleaseCargoSetup()
{
    GCargoSetupHolders.Remove(this);
    if (!GCargoSetupHolders.IsEmpty()) return false;
    UUCSettings* Settings = UUCSettings::Get();
    Settings->ScenarioCargoJson.Reset();
    Settings->ScenarioCargoLevels.Reset(); // the box library releases its prepared levels (DropScenario)
    Settings->ScenarioObstacleLevels.Reset();
    Settings->ScenarioTractorRecordJson.Reset();
    Settings->ScenarioCargoFxJson.Reset();
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
void UUCScenarioSubsystem::HoldCargoSetupForTest() { GCargoSetupHolders.Add(this); }
#endif

bool UUCScenarioSubsystem::HandsCargoSetupTo(const UWorld* World) const
{
    if (State != EState::Loading && State != EState::Starting && State != EState::Running) return false;
    if (!GCargoSetupHolders.Contains(this) || bRunWorldLost) return false;
    return bRunWorldBound && World && World == RunWorld.Get();
}

UUCScenarioSubsystem::ECargoHandoff UUCScenarioSubsystem::ClaimCargoSetup(UWorld* World)
{
    const UGameInstance* Instance = GetGameInstance();
    return ClaimCargoSetup(World, World && World->HasBegunPlay() && Instance && Instance->GetWorld() == World);
}

UUCScenarioSubsystem::ECargoHandoff UUCScenarioSubsystem::ClaimCargoSetup(UWorld* World, bool bEligible)
{
    if (State != EState::Loading && State != EState::Starting && State != EState::Running) return ECargoHandoff::Refused;
    if (!GCargoSetupHolders.Contains(this) || bRunWorldLost) return ECargoHandoff::Refused;
    if (!bRunWorldBound)
    {
        // The run binds its world here when the cargo asks first (cross-review round 3): a cleanup of that world from now on
        // is the run's (OnWorldCleanup), so the game instance's next world is refused the setup and the run fails with
        // the reason. Not yet a world that plays as the game instance's: asked again on the next cargo tick.
        if (!bEligible) return ECargoHandoff::NotYet;
        RunWorld = World;
        bRunWorldBound = true;
    }
    return World == RunWorld.Get() ? ECargoHandoff::Handed : ECargoHandoff::Refused;
}
