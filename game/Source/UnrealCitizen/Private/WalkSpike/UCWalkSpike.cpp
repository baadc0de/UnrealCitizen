// WP-N4 (spike): the fixture (UCWalkSpike.h). TEST FIXTURE: the station, the terrain, the sun, the motion and the walker's
// script are generated here for the spike; none of it is game content or derived from the game's data.
#include "UCWalkSpike.h"
#include "SCFirstPersonCharacter.h"
#include "SCPlayerBody.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/Light.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Info.h"
#include "GameFramework/Volume.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderTimer.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCWalkSpike, Log, All);

using namespace UCWalkSpike;

namespace
{
// Fixture sizes (TEST FIXTURE values, chosen for the spike; cm).
constexpr double DeckBehindCm = 10000;    // the deck reaches this far behind the ship's tail
constexpr double DeckBesideCm = 2000;     // and this far beside its widest point
constexpr double FlightAltitudeCm = 20000; // the brief: 200 m above the terrain
constexpr double TerrainBottomCm = -5000;
constexpr double StationRepeatCm = 6000000; // the terrain run passes the station again every 60 km
constexpr double StationPassCm = 60000;     // 600 m beside the flight line
constexpr double ArriveCm = 60;
constexpr double WaypointTimeoutS = 30;
constexpr double TeleportCm = 100;          // a pose jump beyond this in one tick is a teleport (60 m/s at 60 Hz)
constexpr float SunLux = 2500;              // a sunlit terrain the hold's exposure still reads (8000 lux clipped white)
constexpr double TurnDegS = 180;           // the scripted walker turns at most this fast (a person, not a snap)

double Ms(uint64 Cycles) { return FPlatformTime::ToMilliseconds64(Cycles); }

TSharedRef<FJsonObject> Stats(const TArray<double>& V)
{
    const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("n"), V.Num());
    O->SetNumberField(TEXT("p50"), Percentile(V, 50));
    O->SetNumberField(TEXT("p99"), Percentile(V, 99));
    O->SetNumberField(TEXT("max"), Percentile(V, 100));
    double Sum = 0;
    for (double X : V) Sum += X;
    O->SetNumberField(TEXT("mean"), V.Num() ? Sum / V.Num() : 0);
    return O;
}
TSharedRef<FJsonObject> ObserverJson(const FObserver& O, const FDelayChannel& C)
{
    const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
    J->SetNumberField(TEXT("delay_min_s"), C.MinS);
    J->SetNumberField(TEXT("delay_max_s"), C.MaxS);
    J->SetNumberField(TEXT("buffer_s"), O.BufferS);
    J->SetNumberField(TEXT("sent"), double(C.Sent));
    J->SetNumberField(TEXT("received"), double(O.Received));
    J->SetNumberField(TEXT("stale_received"), double(O.StaleReceived));
    J->SetNumberField(TEXT("late_received"), double(O.LateReceived));
    J->SetNumberField(TEXT("stale_applied"), double(O.StaleApplied));
    J->SetNumberField(TEXT("applications"), double(O.Applications));
    J->SetNumberField(TEXT("transitions"), double(O.Transitions));
    return J;
}
FString PrintJson(const TSharedRef<FJsonObject>& O)
{
    FString Out;
    const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Out);
    FJsonSerializer::Serialize(O, W);
    return Out;
}
TSharedPtr<FJsonObject> GLastResult; // the last finished run (the fixture is gone by then)
} // namespace

namespace UCWalkSpike
{
TSharedPtr<FJsonObject> LastResult() { return GLastResult; }
}

bool FUCWalkSpikeRun::ParseMode(const FString& S, EMode& Out)
{
    if (S == TEXT("control")) Out = EMode::Control;
    else if (S == TEXT("control_terrain")) Out = EMode::ControlTerrain;
    else if (S == TEXT("space")) Out = EMode::Space;
    else if (S == TEXT("terrain")) Out = EMode::Terrain;
    else return false;
    return true;
}
const TCHAR* FUCWalkSpikeRun::ModeName(EMode M)
{
    switch (M)
    {
    case EMode::Control: return TEXT("control");
    case EMode::ControlTerrain: return TEXT("control_terrain");
    case EMode::Space: return TEXT("space");
    case EMode::Terrain: return TEXT("terrain");
    }
    return TEXT("?");
}
bool FUCWalkSpikeRun::ParseWaypoints(const FString& S, TArray<FWaypoint>& Out, FString& Error)
{
    Out.Reset();
    TArray<FString> Points;
    S.ParseIntoArray(Points, TEXT(";"));
    for (const FString& P : Points)
    {
        TArray<FString> F;
        P.ParseIntoArray(F, TEXT(","));
        if (F.Num() < 2 || !F[0].IsNumeric() || !F[1].IsNumeric())
        {
            Error = FString::Printf(TEXT("waypoint \"%s\": x,y[,r][,j] expected"), *P);
            return false;
        }
        FWaypoint W;
        W.At = FVector2D(FCString::Atod(*F[0]), FCString::Atod(*F[1]));
        for (int32 I = 2; I < F.Num(); ++I)
        {
            W.bRun |= F[I] == TEXT("r");
            W.bJump |= F[I] == TEXT("j");
        }
        Out.Add(W);
    }
    return true;
}

void FUCWalkSpikePostTick::ExecuteTick(float DeltaTime, ELevelTick, ENamedThreads::Type, const FGraphEventRef&)
{
    if (Fixture) Fixture->PostPhysicsTick(DeltaTime);
}

AUCWalkSpikeFixture::AUCWalkSpikeFixture()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickGroup = TG_PrePhysics; // ahead of the walker (its tick depends on this actor) and its movement
    Universe = CreateDefaultSubobject<USceneComponent>(TEXT("UniverseRoot_TestFixture"));
    Universe->SetMobility(EComponentMobility::Movable);
    RootComponent = Universe;
    Tags.Add(TEXT("TestFixture"));
}

AUCWalkSpikeFixture* AUCWalkSpikeFixture::Find(const UWorld* World)
{
    if (!World) return nullptr;
    for (TActorIterator<AUCWalkSpikeFixture> It(const_cast<UWorld*>(World)); It; ++It)
        if (!It->IsActorBeingDestroyed()) return *It;
    return nullptr;
}

double AUCWalkSpikeFixture::StationAltitudeCm() const
{
    // The ship's origin is DockLocal.Z above the deck: put it FlightAltitudeCm above the highest terrain top.
    return FlightAltitudeCm + TerrainMaxTopCm + DockLocal.Z;
}

bool AUCWalkSpikeFixture::Begin(const FUCWalkSpikeRun& InRun, FString& Error)
{
    Run = InRun;
    UWorld* World = GetWorld();
    USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(this);
    Ship = Viewer ? Viewer->GetVehicle() : nullptr;
    Walker = Viewer ? Viewer->GetFirstPerson() : nullptr;
    if (!World || !Ship.IsValid() || !Walker.IsValid() || Walker->Vehicle != Ship.Get())
    {
        Error = TEXT("needs a loaded ship and the first-person walker aboard it (run a scenario with camera first)");
        return false;
    }
    if (!Run.Waypoints.IsEmpty() && Run.Waypoints.Num() < 2)
    {
        Error = TEXT("a walker path needs at least two waypoints");
        return false;
    }
    if (!Run.Inject.IsEmpty() && ((Run.Inject != TEXT("transform") && Run.Inject != TEXT("order")) || Run.InjectTick < 0))
    {
        Error = FString::Printf(TEXT("inject: transform@<tick> or order@<tick>, not %s@%lld"), *Run.Inject, Run.InjectTick);
        return false;
    }
    ShipWorld = Ship->GetActorTransform();

    // The deck: where the scenario's floor is behind the ship (the first surface down from the ship's origin height, traced
    // before the hangar is hidden; the bounds' bottom moves with the open ramp, so the trace does not start there), under
    // the ship's whole footprint and DeckBehindCm behind its tail; the station frame's origin is the deck's front edge.
    const FBox Bounds = Ship->CalculateComponentsBoundingBoxInLocalSpace(false, true);
    double FloorZ = Bounds.Min.Z;
    {
        FCollisionQueryParams Params(SCENE_QUERY_STAT(UCWalkSpikeFloor), false);
        Params.AddIgnoredActor(Ship.Get());
        Params.AddIgnoredActor(Walker.Get());
        const FVector From = ShipWorld.TransformPosition(FVector(Bounds.Min.X - 2000, 0, 0));
        const FVector To = ShipWorld.TransformPosition(FVector(Bounds.Min.X - 2000, 0, Bounds.Min.Z - 5000));
        FHitResult Hit;
        if (World->LineTraceSingleByChannel(Hit, From, To, ECC_Pawn, Params)) FloorZ = ShipWorld.InverseTransformPosition(Hit.ImpactPoint).Z;
        UE_LOG(LogUCWalkSpike, Display, TEXT("WALK_SPIKE_FLOOR traced=%d floor_z_cm=%.2f bounds=%s"), Hit.bBlockingHit, FloorZ, *Bounds.ToString());
    }
    DockLocal = FVector(Bounds.Max.X, 0, FloorZ);

    HideScene();
    UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
    BuildStation(Material);
    NX = NY = FMath::Clamp(Run.TerrainN, 4, 256);
    if (Run.HasTerrain()) BuildTerrain(Material);

    // The universe: the station frame at its origin (space) or StationAltitude above the terrain base (terrain); the ship
    // starts docked: the station's origin at DockLocal in the ship's frame.
    StationUniverse = Run.HasTerrain() ? FTransform(FVector(0, 0, StationAltitudeCm())) : FTransform::Identity;
    Station->SetRelativeTransform(StationUniverse);
    ShipStart = FTransform(DockLocal).Inverse() * StationUniverse;
    Motion = FShipMotion();
    Motion.bMoving = Run.IsMoving();
    SimT = 0;
    const FTransform P0 = ShipInUniverse(MotionT());
    Universe->SetWorldTransform(UniverseRootWorld(P0, ShipWorld), false, nullptr, ETeleportType::TeleportPhysics);
    if (Run.Mode == FUCWalkSpikeRun::EMode::Terrain) PlaceStationFor(P0.GetLocation().X);
    if (Terrain) StreamTerrain(P0.GetLocation().X);

    ASCFirstPersonCharacter* C = Walker.Get();
    if (!Run.Waypoints.IsEmpty())
    {
        const FVector2D A = Run.Waypoints[0].At, B = Run.Waypoints[1].At;
        if (!C->TeleportToFloor(ShipWorld.TransformPosition(FVector(A.X, A.Y, Run.StartFloorZ))))
        {
            Error = FString::Printf(TEXT("the walker does not fit at the first waypoint %s (floor z %.1f)"), *A.ToString(), Run.StartFloorZ);
            ShowScene();
            return false;
        }
        C->SetVehicleRelativeView(FMath::RadiansToDegrees(FMath::Atan2(B.Y - A.Y, B.X - A.X)), 0);
        Waypoint = 1;
    }
    C->AddTickPrerequisiteActor(this); // the root moves and the input is set before the walker and its movement tick

    PostTick.Fixture = this;
    PostTick.TickGroup = TG_PostPhysics;
    PostTick.bCanEverTick = true;
    PostTick.RegisterTickFunction(GetLevel());

    ChannelA = FDelayChannel();
    ChannelA.MinS = 0.06;
    ChannelA.MaxS = 0.14; // reorders (the spread is wider than the 50 ms send interval), never later than the buffer
    ChannelA.Rng.Initialize(Run.Seed);
    ObserverA = FObserver();
    ObserverA.BufferS = 0.2;
    ChannelB = FDelayChannel();
    ChannelB.MinS = 0.02;
    ChannelB.MaxS = 0.4; // stress: some samples arrive after the display time passed them, stale ones after a switch
    ChannelB.Rng.Initialize(Run.Seed + 1);
    ObserverB = FObserver();
    ObserverB.BufferS = 0.15;
    // The observers know the frames' poses (scripted here; a publication's frame ancestry in the real path).
    const auto Convert = [this](EFrame From, EFrame To, double T, const FVector& L) {
        return FrameInUniverse(To, T).InverseTransformPosition(FrameInUniverse(From, T).TransformPosition(L));
    };
    ObserverA.Convert = Convert;
    ObserverB.Convert = Convert;
    ObserverH = ObserverA;
    ObserverH.bHermite = true;
    Frames = FFrameTracker();
    Gen = 0;
    PrevWorld = C->GetActorLocation();

    bFixedWas = FApp::UseFixedTimeStep();
    FixedDeltaWas = FApp::GetFixedDeltaTime();
    if (Run.OutDir.IsEmpty()) Run.OutDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("WalkSpike"), Run.Label);
    Run.OutDir = FPaths::ConvertRelativePathToFull(Run.OutDir);
    IFileManager::Get().MakeDirectory(*FPaths::Combine(Run.OutDir, TEXT("shots")), true);
    if (Run.FixedFps > 0)
    {
        FApp::SetUseFixedTimeStep(true);
        FApp::SetFixedDeltaTime(1.0 / Run.FixedFps);
    }
    // The rendered work stays the same for the run: dynamic resolution would trade resolution for frame time.
    if (GEngine) { GEngine->PauseDynamicResolution(); bDynResPaused = true; }

    TicksCsv = TEXT("tick,t,ship_x_cm,ship_y_cm,ship_z_cm,yaw_deg,frame,epoch,on_floor,move_mode,gen,err_a_mm,err_b_mm,err_h_mm,near_teleport\n");
    FramesCsv = TEXT("tick,wall_ms,game_ms,render_ms,gpu_ms,root_us,stream_us,settling,motion_t\n");
    TickIndex = -1;
    SettleTicks = 30;
    SimT = 0;
    ShownMotionT = -1;
    PoseJumpTick = -100000;
    LastWall = 0;
    NextShotT = 0;
    WaypointSince = 0;
    bRunning = true;
    SetActorTickEnabled(true);
    UE_LOG(LogUCWalkSpike, Display, TEXT("WALK_SPIKE_BEGIN label=%s mode=%s seconds=%.0f waypoints=%d fixed_fps=%.0f t0=%.1f freeze_step=%.1f terrain_n=%d collision=%d inject=%s@%lld dock_local=%s station=%s ship_world=%s TEST_FIXTURE=1"),
           *Run.Label, FUCWalkSpikeRun::ModeName(Run.Mode), Run.Seconds, Run.Waypoints.Num(), Run.FixedFps, Run.T0, Run.FreezeStepS, NX,
           int32(Run.bTerrainCollision), *Run.Inject, Run.InjectTick, *DockLocal.ToCompactString(), *StationUniverse.GetLocation().ToCompactString(),
           *ShipWorld.ToString());
    return true;
}

void AUCWalkSpikeFixture::HideScene()
{
    // The scenario's hangar and what stands in it (the map's own meshes and lights, the environment, actors away from the
    // ship such as cargo on the hangar's elevator): the ship flies, so its surroundings are the synthetic universe only.
    const ASCVehicle* Env = USCViewerSubsystem::Get(this) ? USCViewerSubsystem::Get(this)->GetEnvironment() : nullptr;
    const ASCVehicle* Kit = Walker.IsValid() && Walker->Body ? Walker->Body->GetKit() : nullptr;
    const FBox Bounds = Ship->GetComponentsBoundingBox(true, true);
    const double Reach = Bounds.GetExtent().Size() + 2000;
    auto Keep = [&](const AActor* A) {
        for (const AActor* P = A; P; P = P->GetAttachParentActor())
            if (P == Ship.Get() || P == Walker.Get() || P == this || P == Kit) return true;
        return A->GetOwner() == Walker.Get() || A->IsA<AInfo>() || A->IsA<AVolume>() || A->IsA<AController>() || A->IsA<APlayerCameraManager>() ||
               A->IsA<APawn>();
    };
    int32 Count = 0;
    for (TActorIterator<AActor> It(GetWorld()); It; ++It)
    {
        AActor* A = *It;
        if (A->IsHidden() || Keep(A)) continue;
        const bool bScene = A == Env || A->IsA<AStaticMeshActor>() || A->IsA<ALight>() || A->IsA<ASCVehicle>();
        bool bAway = false;
        if (!bScene)
        {
            TInlineComponentArray<UPrimitiveComponent*> Prims(A);
            bAway = !Prims.IsEmpty() && FVector::Dist(A->GetActorLocation(), Bounds.GetCenter()) > Reach;
        }
        if (!bScene && !bAway) continue;
        FHiddenActor& H = Hidden.AddDefaulted_GetRef();
        H.Actor = A;
        H.bCollision = A->GetActorEnableCollision();
        A->ForEachComponent<ULightComponent>(false, [&H](ULightComponent* L) {
            H.Lights.Add({L, L->GetVisibleFlag()});
            L->SetVisibility(false);
        });
        A->SetActorHiddenInGame(true);
        A->SetActorEnableCollision(false);
        ++Count;
    }
    UE_LOG(LogUCWalkSpike, Display, TEXT("WALK_SPIKE_HIDE actors=%d environment=%s"), Count, Env ? *Env->GetName() : TEXT("-"));
}

void AUCWalkSpikeFixture::ShowScene()
{
    // Each actor as it was found: visible (only visible actors were hidden), its collision switch, each light's visibility.
    for (const FHiddenActor& H : Hidden)
        if (AActor* A = H.Actor.Get())
        {
            A->SetActorHiddenInGame(false);
            A->SetActorEnableCollision(H.bCollision);
            for (const auto& [L, bVisible] : H.Lights)
                if (ULightComponent* Light = L.Get()) Light->SetVisibility(bVisible);
        }
    if (!Hidden.IsEmpty()) UE_LOG(LogUCWalkSpike, Display, TEXT("WALK_SPIKE_SHOW actors=%d"), Hidden.Num());
    Hidden.Reset();
}

void AUCWalkSpikeFixture::BuildStation(UMaterialInterface* Material)
{
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    Station = NewObject<USceneComponent>(this, TEXT("SyntheticStation_TestFixture"));
    Station->SetMobility(EComponentMobility::Movable);
    Station->SetupAttachment(Universe);
    Station->RegisterComponent();
    const FBox B = Ship->CalculateComponentsBoundingBoxInLocalSpace(false, true);
    const double L = B.GetSize().X + DeckBehindCm, W = B.GetSize().Y + 2 * DeckBesideCm;
    auto Part = [&](const TCHAR* Name, const FVector& Centre, const FVector& Size, const FLinearColor& Colour, bool bCollide) {
        UStaticMeshComponent* P = NewObject<UStaticMeshComponent>(this, Name);
        P->SetMobility(EComponentMobility::Movable); // under a moving root (SceneComponent.cpp:2380 refuses static children)
        P->SetStaticMesh(Cube);
        P->SetupAttachment(Station);
        P->SetRelativeLocation(Centre);
        P->SetRelativeScale3D(Size / 100.0);
        P->SetCollisionProfileName(bCollide ? UCollisionProfile::BlockAll_ProfileName : UCollisionProfile::NoCollision_ProfileName);
        P->ComponentTags.Add(TEXT("TestFixture"));
        if (Material)
        {
            UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Material, this);
            M->SetVectorParameterValue(TEXT("Color"), Colour);
            P->SetMaterial(0, M);
        }
        P->RegisterComponent();
        StationParts.Add(P);
        return P;
    };
    Deck = Part(TEXT("StationDeck_TestFixture"), FVector(-L / 2, 0, -100), FVector(L, W, 200), FLinearColor(0.35f, 0.35f, 0.32f), true);
    Part(TEXT("StationBody_TestFixture"), FVector(-L / 2, 0, -2300), FVector(L * 1.05, W * 1.05, 4000), FLinearColor(0.12f, 0.13f, 0.15f), false);
    Part(TEXT("StationWall_TestFixture"), FVector(-L - 200, 0, 2500), FVector(400, W, 5000), FLinearColor(0.5f, 0.45f, 0.3f), true);
    for (const double Y : {-1.0, 1.0})
        for (const double X : {-L + 300, -300.0})
            Part(*FString::Printf(TEXT("StationPillar_%d_%d_TestFixture"), int32(X), int32(Y)), FVector(X, Y * (W / 2 - 300), 4000), FVector(600, 600, 8000),
                 FLinearColor(0.6f, 0.2f, 0.1f), true);
    Part(TEXT("StationBeam_TestFixture"), FVector(-L + 300, 0, 8200), FVector(600, W, 400), FLinearColor(0.6f, 0.2f, 0.1f), false);
    for (const double Y : {-0.25, 0.25})
    {
        UPointLightComponent* Lamp = NewObject<UPointLightComponent>(this);
        Lamp->SetMobility(EComponentMobility::Movable);
        Lamp->SetupAttachment(Station);
        Lamp->SetRelativeLocation(FVector(-L / 2, Y * W, 1500));
        Lamp->SetIntensityUnits(ELightUnits::Candelas);
        Lamp->SetIntensity(3000);
        Lamp->SetAttenuationRadius(5000);
        Lamp->SetCastShadows(true);
        Lamp->RegisterComponent();
    }
    // The sun: fixed in the universe, so it turns with the root as the ship rolls.
    UDirectionalLightComponent* Sun = NewObject<UDirectionalLightComponent>(this, TEXT("SyntheticSun_TestFixture"));
    Sun->SetMobility(EComponentMobility::Movable);
    Sun->SetupAttachment(Universe);
    Sun->SetRelativeRotation(FRotator(-35, 40, 0));
    Sun->SetIntensity(SunLux);
    Sun->SetCastShadows(true);
    Sun->SetForwardShadingPriority(1);
    Sun->RegisterComponent();
}

void AUCWalkSpikeFixture::BuildTerrain(UMaterialInterface* Material)
{
    Terrain = NewObject<UInstancedStaticMeshComponent>(this, TEXT("SyntheticTerrain_TestFixture"));
    Terrain->SetMobility(EComponentMobility::Movable);
    Terrain->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Terrain->SetupAttachment(Universe);
    Terrain->SetCollisionProfileName(Run.bTerrainCollision ? UCollisionProfile::BlockAll_ProfileName : UCollisionProfile::NoCollision_ProfileName);
    Terrain->ComponentTags.Add(TEXT("TestFixture"));
    if (Material)
    {
        UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Material, this);
        M->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.28f, 0.24f, 0.16f));
        Terrain->SetMaterial(0, M);
    }
    Terrain->RegisterComponent();
    TArray<FTransform> Init;
    Init.Init(FTransform::Identity, NX * NY);
    Terrain->AddInstances(Init, false);
}

FTransform AUCWalkSpikeFixture::TerrainInstance(int64 Row, int64 Col) const
{
    const double Top = TerrainTopCm(Row, Col);
    const double Height = Top - TerrainBottomCm;
    return FTransform(FQuat::Identity, FVector(double(Row - TerrainBaseRow) * TileCm + TileCm / 2, double(Col) * TileCm + TileCm / 2, TerrainBottomCm + Height / 2),
                      FVector(TileCm / 100, TileCm / 100, Height / 100));
}

void AUCWalkSpikeFixture::StreamTerrain(double ShipX)
{
    // Rows recycle as the ship passes them; the component is rebased every RebaseRows rows so the per-instance (float)
    // transforms stay near the component's origin.
    const int64 Centre = FMath::FloorToInt64(ShipX / TileCm);
    const int64 Base = (Centre >= 0 ? Centre / RebaseRows : (Centre - RebaseRows + 1) / RebaseRows) * RebaseRows;
    auto WriteRow = [&](int64 Row) {
        const int32 Slot = int32(((Row % NX) + NX) % NX);
        TArray<FTransform> T;
        T.Reserve(NY);
        for (int32 C = 0; C < NY; ++C) T.Add(TerrainInstance(Row, C - NY / 2));
        Terrain->BatchUpdateInstancesTransforms(Slot * NY, T, false, true, true);
    };
    if (Base != TerrainBaseRow)
    {
        TerrainBaseRow = Base;
        Terrain->SetRelativeLocation(FVector(double(Base) * TileCm, 0, 0));
        for (int64 R = Centre - NX / 2; R < Centre + NX / 2; ++R) WriteRow(R);
        TerrainCentreRow = Centre;
        ++TerrainRebases;
        UE_LOG(LogUCWalkSpike, Display, TEXT("WALK_SPIKE_REBASE tick=%lld base_row=%lld"), TickIndex, Base);
        return;
    }
    if (Centre == TerrainCentreRow) return;
    const int64 OldLo = TerrainCentreRow - NX / 2, OldHi = TerrainCentreRow + NX / 2;
    for (int64 R = Centre - NX / 2; R < Centre + NX / 2; ++R)
        if (R < OldLo || R >= OldHi) { WriteRow(R); ++TerrainRowsRecycled; }
    TerrainCentreRow = Centre;
}

void AUCWalkSpikeFixture::PlaceStationFor(double ShipX)
{
    const int64 K = FMath::FloorToInt64((ShipX + StationRepeatCm / 2) / StationRepeatCm);
    if (K == StationRepeat) return;
    StationRepeat = K;
    StationUniverse = FTransform(FVector(double(K) * StationRepeatCm, K == 0 ? 0.0 : StationPassCm, StationAltitudeCm()));
    Station->SetRelativeTransform(StationUniverse, false, nullptr, ETeleportType::TeleportPhysics);
}

FTransform AUCWalkSpikeFixture::FrameInUniverse(EFrame F, double T) const
{
    return F == EFrame::Station ? StationUniverse : ShipInUniverse(T);
}

double AUCWalkSpikeFixture::MotionT() const
{
    // The motion clock: from T0, or held at T0 + k * FreezeStepS (a stationary universe shown at in-flight poses).
    return Run.FreezeStepS > 0 ? Run.T0 + FMath::FloorToDouble(SimT / Run.FreezeStepS) * Run.FreezeStepS : Run.T0 + SimT;
}

bool AUCWalkSpikeFixture::TruthAt(double T, FTruth& Out) const
{
    // The tick at or before T by the ticks' own times (not a tick count from the latest step), interpolated to T within one
    // frame, epoch and discontinuity generation.
    if (Truth.IsEmpty() || T < Truth[0].T) return false;
    const int32 I = FMath::Max(0, Algo::UpperBoundBy(Truth, T, &FTruth::T) - 1);
    Out = Truth[I];
    if (Truth.IsValidIndex(I + 1) && T > Truth[I].T)
    {
        const FTruth& N = Truth[I + 1];
        if (N.Frame == Out.Frame && N.Epoch == Out.Epoch && N.Gen == Out.Gen && N.T > Out.T)
        {
            const double A = (T - Out.T) / (N.T - Out.T);
            Out.Local = FMath::Lerp(Out.Local, N.Local, A);
            Out.Yaw = Out.Yaw + FRotator::NormalizeAxis(float(N.Yaw - Out.Yaw)) * A;
            Out.T = T;
        }
    }
    return true;
}

void AUCWalkSpikeFixture::Steer()
{
    ASCFirstPersonCharacter* C = Walker.Get();
    if (Run.Waypoints.IsEmpty() || !C) return;
    const FVector L = ShipWorld.InverseTransformPosition(C->GetActorLocation());
    FVector2D D = Run.Waypoints[Waypoint].At - FVector2D(L.X, L.Y);
    const bool bArrived = D.Size() < ArriveCm;
    if (bArrived || SimT - WaypointSince > WaypointTimeoutS)
    {
        if (bArrived)
        {
            ++WaypointsReached;
            if (Run.Waypoints[Waypoint].bJump) { C->Jump(); ++Jumps; }
        }
        else
        {
            ++WaypointTimeouts;
            UE_LOG(LogUCWalkSpike, Warning, TEXT("WALK_SPIKE_WAYPOINT_TIMEOUT index=%d at=%s target=%s"), Waypoint, *L.ToCompactString(),
                   *Run.Waypoints[Waypoint].At.ToString());
        }
        Waypoint = (Waypoint + 1) % Run.Waypoints.Num();
        if (Waypoint == 0) ++Laps;
        WaypointSince = SimT;
        D = Run.Waypoints[Waypoint].At - FVector2D(L.X, L.Y);
    }
    // Turn toward the waypoint at TurnDegS; forward input falls off with the heading error (turns on the spot past 90°).
    const double Now = C->GetVehicleRelativeView().Yaw, Want = FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
    const double Err = FRotator::NormalizeAxis(float(Want - Now));
    const double Step = TurnDegS * (Run.FixedFps > 0 ? 1.0 / Run.FixedFps : GetWorld()->GetDeltaSeconds());
    double Yaw = Now + FMath::Clamp(Err, -Step, Step);
    FVector Input(FMath::Max(0.0, FMath::Cos(FMath::DegreesToRadians(Err))), 0, 0);
    bool bRun = Run.Waypoints[Waypoint].bRun;
    if (Run.Inject == TEXT("order") && TickIndex >= Run.InjectTick)
    {
        // Injected tick-order error: this tick applies the steering computed one tick earlier.
        const double NewYaw = Yaw;
        const FVector NewInput = Input;
        const bool bNewRun = bRun;
        if (bHavePending) { Yaw = PendingYaw; Input = PendingInput; bRun = bPendingRun; }
        PendingYaw = NewYaw;
        PendingInput = NewInput;
        bPendingRun = bNewRun;
        bHavePending = true;
    }
    C->SetVehicleRelativeView(Yaw, 0);
    C->HoldMoveInput(Input, 0.5f, bRun);
}

EFrame AUCWalkSpikeFixture::FrameUnder() const
{
    const ASCFirstPersonCharacter* C = Walker.Get();
    const FFindFloorResult& Floor = C->GetCharacterMovement()->CurrentFloor;
    const UPrimitiveComponent* P = Floor.bBlockingHit ? Floor.HitResult.GetComponent() : nullptr;
    if (!P) return EFrame::None;
    if (P->GetOwner() == this) return EFrame::Station;
    for (const AActor* A = P->GetOwner(); A; A = A->GetAttachParentActor())
        if (A == Ship.Get()) return EFrame::Ship;
    return EFrame::None;
}

void AUCWalkSpikeFixture::Shoot()
{
    // A window of consecutive frames (every tick of [ShotFrom, ShotTo]).
    if (Run.ShotFrom >= 0 && TickIndex >= Run.ShotFrom && TickIndex <= Run.ShotTo)
    {
        const FString Path = FPaths::Combine(Run.OutDir, TEXT("shots"), FString::Printf(TEXT("%s-tick%06lld.png"), *Run.Label, TickIndex));
        FScreenshotRequest::RequestScreenshot(Path, false, false);
        Shots.Add(FPaths::GetCleanFilename(Path));
    }
    if (Run.ShotEveryS <= 0) return;
    if (BurstLeft == 0 && SimT >= NextShotT)
    {
        BurstLeft = Run.ShotBurst;
        BurstWait = 0;
        NextShotT += Run.ShotEveryS;
        ++ShotSeries;
    }
    if (BurstLeft > 0 && BurstWait-- <= 0)
    {
        const FString Path = FPaths::Combine(Run.OutDir, TEXT("shots"),
                                             FString::Printf(TEXT("%s-%03d-%d-t%04.0f.png"), *Run.Label, ShotSeries, Run.ShotBurst - BurstLeft, SimT));
        FScreenshotRequest::RequestScreenshot(Path, false, false);
        Shots.Add(FPaths::GetCleanFilename(Path));
        --BurstLeft;
        BurstWait = Run.ShotBurstTicks - 1;
    }
}

void AUCWalkSpikeFixture::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bRunning) return;
    if (bFinishPending) { Finish(TEXT("done")); return; }
    const double NowWall = FPlatformTime::Seconds();
    WallMs = LastWall > 0 ? (NowWall - LastWall) * 1000 : 0;
    LastWall = NowWall;
    if (!Ship.IsValid() || !Walker.IsValid()) { Finish(TEXT("ship or walker gone")); return; }
    if (SettleTicks > 0)
    {
        --SettleTicks; // the walker lands on its floor before tick 0; the universe holds at the first pose
        return;
    }
    if (++TickIndex > 0) SimT += DeltaSeconds;
    ShipDriftMaxCm = FMath::Max(ShipDriftMaxCm, (Ship->GetActorLocation() - ShipWorld.GetLocation()).Size());

    // The root move: the whole universe under one root, the ship's pose inverted into it.
    const double T = MotionT();
    if (T != ShownMotionT)
    {
        if (Run.FreezeStepS > 0 && ShownMotionT >= 0) PoseJumpTick = TickIndex; // a frozen view jumped to its next pose
        ShownMotionT = T;
    }
    const uint64 C0 = FPlatformTime::Cycles64();
    const FTransform P = ShipInUniverse(T);
    Universe->SetWorldTransform(UniverseRootWorld(P, ShipWorld), false, nullptr, ETeleportType::TeleportPhysics);
    const uint64 C1 = FPlatformTime::Cycles64();
    if (Run.Mode == FUCWalkSpikeRun::EMode::Terrain) PlaceStationFor(P.GetLocation().X);
    if (Terrain) StreamTerrain(P.GetLocation().X);
    const uint64 C2 = FPlatformTime::Cycles64();
    RootUs = Ms(C1 - C0) * 1000;
    StreamUs = Ms(C2 - C1) * 1000;
    Steer();
    Shoot();
}

void AUCWalkSpikeFixture::PostPhysicsTick(float DeltaSeconds)
{
    if (!bRunning || TickIndex < 0) return;
    ASCFirstPersonCharacter* C = Walker.Get();
    if (!C) return;
    const FVector World = C->GetActorLocation();
    // Injected transform error (TEST): from InjectTick on, the pose is expressed in a held frame 1 mm off along X.
    const FVector Injected = Run.Inject == TEXT("transform") && TickIndex >= Run.InjectTick ? FVector(0.1, 0, 0) : FVector::ZeroVector;
    const FVector ShipLocal = ShipWorld.InverseTransformPosition(World) + Injected;
    const UCharacterMovementComponent* Move = C->GetCharacterMovement();
    const bool bOnFloor = Move->IsMovingOnGround();
    Frames.Update(FrameUnder(), bOnFloor);
    {
        // The floor the walker stands on, logged when it changes (which component of which frame).
        const FFindFloorResult& Fl = Move->CurrentFloor;
        const UPrimitiveComponent* P = Fl.bBlockingHit ? Fl.HitResult.GetComponent() : nullptr;
        if (P != LastFloor.Get() || bOnFloor != bLastOnFloor)
        {
            UE_LOG(LogUCWalkSpike, Display, TEXT("WALK_SPIKE_FLOOR_CHANGE tick=%lld floor=%s owner=%s on_floor=%d mode=%d ship_local=%s dist=%.2f"), TickIndex,
                   P ? *P->GetName() : TEXT("-"), P && P->GetOwner() ? *P->GetOwner()->GetName() : TEXT("-"), bOnFloor, int32(Move->MovementMode.GetValue()),
                   *ShipLocal.ToCompactString(), Fl.bBlockingHit ? Fl.FloorDist : -1.0);
            LastFloor = P;
            bLastOnFloor = bOnFloor;
        }
    }
    // A jump of the pose no walker can make in one tick (a scripted setup teleport) starts a new discontinuity generation.
    const bool bTeleport = TickIndex > 0 && FVector::Dist(World, PrevWorld) > TeleportCm;
    if (bTeleport)
    {
        ++Gen;
        Teleports.Add(TickIndex);
        UE_LOG(LogUCWalkSpike, Display, TEXT("WALK_SPIKE_TELEPORT tick=%lld jump_cm=%.1f gen=%u"), TickIndex, FVector::Dist(World, PrevWorld), Gen);
    }
    PrevWorld = World;
    const FTransform FrameWorld = Frames.Current == EFrame::Station ? Station->GetComponentTransform() : ShipWorld;
    const FVector Local = FrameWorld.InverseTransformPosition(World);
    const double Yaw = (FrameWorld.GetRotation().Inverse() * C->GetViewRotation().Quaternion()).Rotator().Yaw;
    // The sender's velocity in its frame: the last tick's displacement (zero across a teleport or a frame switch).
    FVector Velocity = FVector::ZeroVector;
    if (!Truth.IsEmpty() && !bTeleport && Truth.Last().Frame == Frames.Current && Truth.Last().Epoch == Frames.Epoch && SimT > Truth.Last().T)
        Velocity = (Local - Truth.Last().Local) / (SimT - Truth.Last().T);
    Truth.Add({Frames.Current, Frames.Epoch, Gen, SimT, Local, Yaw});

    // 20 Hz samples at 60 Hz ticks; the channels see the same samples (channel A feeds the linear and the Hermite observer).
    if (TickIndex % 3 == 0)
    {
        const FPoseSample S = FPoseSample::Make(Frames.Current, Frames.Epoch, TickIndex, SimT, Local, Yaw, Velocity, Gen);
        ChannelA.Send(S, SimT);
        ChannelB.Send(S, SimT);
    }
    ChannelA.Deliver(SimT, [&](const FPoseSample& S) { ObserverA.Receive(S); ObserverH.Receive(S); });
    ChannelB.Deliver(SimT, [&](const FPoseSample& S) { ObserverB.Receive(S); });
    // The observer's placement against the sender's pose at the same display time. bNearTeleport: a setup teleport lies
    // within the samples around the display time (kept apart from continuous traversal).
    auto Error = [&](FObserver& O, double& OutYaw, bool& bNearTeleport, bool& bOnSample) -> double {
        EFrame F;
        uint32 Epoch;
        FVector L;
        double Y;
        const double DisplayT = SimT - O.BufferS;
        FTruth Tr;
        if (!TruthAt(DisplayT, Tr) || !O.Place(DisplayT, F, Epoch, L, Y)) return -1;
        const int32 At = FMath::Max(0, Algo::UpperBoundBy(Truth, DisplayT + 1e-9, &FTruth::T) - 1);
        bOnSample = FMath::IsNearlyEqual(Truth[At].T, DisplayT, 1e-6) && (At % 3) == 0;
        bNearTeleport = false;
        for (const int64 Tt : Teleports) bNearTeleport |= Tt >= At - 3 && Tt <= At + 3;
        if (F != Tr.Frame) L = FrameInUniverse(Tr.Frame, DisplayT).InverseTransformPosition(FrameInUniverse(F, DisplayT).TransformPosition(L));
        OutYaw = F == Tr.Frame ? FMath::Abs(FRotator::NormalizeAxis(float(Y - Tr.Yaw))) : -1;
        return (L - Tr.Local).Size() * 10.0; // mm
    };
    double YawA = -1, YawB = -1, YawH = -1;
    bool bTpA = false, bTpB = false, bTpH = false, bSampleA = false, bSampleB = false, bSampleH = false;
    const double EA = Error(ObserverA, YawA, bTpA, bSampleA), EB = Error(ObserverB, YawB, bTpB, bSampleB), EH = Error(ObserverH, YawH, bTpH, bSampleH);
    if (EA >= 0) (bTpA ? ErrTeleportA : ErrA).Add(EA);
    if (EA >= 0 && !bTpA && bSampleA) ErrASamples.Add(EA); // a display time on a sample: the quantization alone
    if (YawA >= 0 && !bTpA) YawErrA.Add(YawA);
    if (EH >= 0) (bTpH ? ErrTeleportH : ErrH).Add(EH);
    if (EH >= 0 && !bTpH && bSampleH) ErrHSamples.Add(EH);
    if (EB >= 0 && !bTpB) ErrB.Add(EB);

    const double GameMs = Ms(GGameThreadTime), RenderMs = Ms(GRenderThreadTime), GpuMs = Ms(RHIGetGPUFrameCycles(0));
    // Frames just after a frozen view jumped to its next pose rebuild their caches: marked, left out of the comparison.
    const bool bSettling = TickIndex - PoseJumpTick < 60;
    if (TickIndex > 0)
    {
        Root.Add(RootUs);
        Stream.Add(StreamUs);
        Wall.Add(WallMs);
        Game.Add(GameMs);
        Render.Add(RenderMs);
        Gpu.Add(GpuMs);
    }
    TicksCsv += FString::Printf(TEXT("%lld,%.5f,%.6f,%.6f,%.6f,%.4f,%d,%u,%d,%d,%u,%.3f,%.3f,%.3f,%d\n"), TickIndex, SimT, ShipLocal.X, ShipLocal.Y,
                                ShipLocal.Z, FRotator::NormalizeAxis(float(C->GetVehicleRelativeView().Yaw)), int32(Frames.Current), Frames.Epoch, bOnFloor,
                                int32(Move->MovementMode.GetValue()), Gen, EA, EB, EH, int32(bTpA || bTpH));
    FramesCsv += FString::Printf(TEXT("%lld,%.3f,%.3f,%.3f,%.3f,%.2f,%.2f,%d,%.4f\n"), TickIndex, WallMs, GameMs, RenderMs, GpuMs, RootUs, StreamUs,
                                 int32(bSettling), ShownMotionT);
    if (SimT >= Run.Seconds) bFinishPending = true; // finished at the next tick, outside this tick function
}

TSharedRef<FJsonObject> AUCWalkSpikeFixture::Status() const
{
    const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetStringField(TEXT("label"), Run.Label);
    O->SetStringField(TEXT("mode"), FUCWalkSpikeRun::ModeName(Run.Mode));
    O->SetBoolField(TEXT("running"), bRunning);
    O->SetBoolField(TEXT("test_fixture"), true);
    O->SetNumberField(TEXT("tick"), double(TickIndex));
    O->SetNumberField(TEXT("sim_s"), SimT);
    O->SetNumberField(TEXT("seconds"), Run.Seconds);
    O->SetNumberField(TEXT("motion_t"), MotionT());
    O->SetNumberField(TEXT("speed_ms"), Motion.Speed(MotionT()) / 100);
    O->SetNumberField(TEXT("roll_deg"), FMath::Fmod(Motion.RollDeg(MotionT()), 360.0));
    O->SetStringField(TEXT("frame"), FrameName(Frames.Current));
    O->SetNumberField(TEXT("epoch"), Frames.Epoch);
    O->SetNumberField(TEXT("switches"), double(Frames.Switches));
    O->SetNumberField(TEXT("laps"), double(Laps));
    O->SetNumberField(TEXT("waypoint"), Waypoint);
    O->SetStringField(TEXT("out"), Run.OutDir);
    if (!EndReason.IsEmpty()) O->SetStringField(TEXT("end"), EndReason);
    return O;
}

void AUCWalkSpikeFixture::WriteResults()
{
    const TSharedRef<FJsonObject> O = Status();
    O->SetNumberField(TEXT("ticks"), double(TickIndex + 1));
    O->SetNumberField(TEXT("fixed_fps"), Run.FixedFps);
    O->SetNumberField(TEXT("waypoints_reached"), double(WaypointsReached));
    O->SetNumberField(TEXT("waypoint_timeouts"), double(WaypointTimeouts));
    O->SetNumberField(TEXT("jumps"), double(Jumps));
    if (const ASCFirstPersonCharacter* C = Walker.Get())
    {
        O->SetNumberField(TEXT("capsule_hits"), C->CapsuleHits);
        O->SetNumberField(TEXT("recoveries"), C->RecoveryCount);
    }
    O->SetNumberField(TEXT("ship_drift_max_cm"), ShipDriftMaxCm);
    O->SetNumberField(TEXT("distance_km"), (Motion.Distance(MotionT()) - Motion.Distance(Run.T0)) / 100000);
    O->SetNumberField(TEXT("t0"), Run.T0);
    O->SetNumberField(TEXT("freeze_step_s"), Run.FreezeStepS);
    O->SetStringField(TEXT("inject"), Run.Inject.IsEmpty() ? FString() : FString::Printf(TEXT("%s@%lld"), *Run.Inject, Run.InjectTick));
    O->SetNumberField(TEXT("teleports"), Teleports.Num());
    O->SetNumberField(TEXT("max_speed_ms"), Motion.MaxSpeedCmS / 100);
    O->SetNumberField(TEXT("roll_deg_s"), Motion.bMoving ? Motion.RollDegS : 0);
    O->SetStringField(TEXT("dock_local_cm"), DockLocal.ToCompactString());
    const TSharedRef<FJsonObject> T = MakeShared<FJsonObject>();
    T->SetBoolField(TEXT("present"), Terrain != nullptr);
    T->SetNumberField(TEXT("instances"), Terrain ? Terrain->GetInstanceCount() : 0);
    T->SetNumberField(TEXT("rows_recycled"), double(TerrainRowsRecycled));
    T->SetNumberField(TEXT("rebases"), double(TerrainRebases));
    T->SetNumberField(TEXT("n"), NX);
    T->SetBoolField(TEXT("collision"), Run.bTerrainCollision);
    O->SetObjectField(TEXT("terrain"), T);
    O->SetNumberField(TEXT("station_repeats"), double(FMath::Max<int64>(0, StationRepeat)));
    const TSharedRef<FJsonObject> F = MakeShared<FJsonObject>();
    F->SetNumberField(TEXT("sender_switches"), double(Frames.Switches));
    F->SetNumberField(TEXT("final_epoch"), Frames.Epoch);
    F->SetObjectField(TEXT("observer_a"), ObserverJson(ObserverA, ChannelA));
    F->SetObjectField(TEXT("observer_b"), ObserverJson(ObserverB, ChannelB));
    F->SetObjectField(TEXT("observer_h"), ObserverJson(ObserverH, ChannelA));
    O->SetObjectField(TEXT("frames"), F);
    const TSharedRef<FJsonObject> E = MakeShared<FJsonObject>();
    E->SetObjectField(TEXT("observer_a_mm"), Stats(ErrA));
    E->SetObjectField(TEXT("observer_a_at_samples_mm"), Stats(ErrASamples));
    E->SetObjectField(TEXT("observer_a_yaw_deg"), Stats(YawErrA));
    E->SetObjectField(TEXT("observer_b_mm"), Stats(ErrB));
    E->SetObjectField(TEXT("observer_h_mm"), Stats(ErrH));
    E->SetObjectField(TEXT("observer_h_at_samples_mm"), Stats(ErrHSamples));
    E->SetObjectField(TEXT("observer_a_near_teleport_mm"), Stats(ErrTeleportA));
    E->SetObjectField(TEXT("observer_h_near_teleport_mm"), Stats(ErrTeleportH));
    O->SetObjectField(TEXT("observer_error"), E);
    const TSharedRef<FJsonObject> K = MakeShared<FJsonObject>();
    K->SetObjectField(TEXT("root_move_us"), Stats(Root));
    K->SetObjectField(TEXT("fixture_stream_us"), Stats(Stream));
    K->SetObjectField(TEXT("frame_wall_ms"), Stats(Wall));
    K->SetObjectField(TEXT("game_thread_ms"), Stats(Game));
    K->SetObjectField(TEXT("render_thread_ms"), Stats(Render));
    K->SetObjectField(TEXT("gpu_ms"), Stats(Gpu));
    O->SetObjectField(TEXT("costs"), K);
    TArray<TSharedPtr<FJsonValue>> ShotList;
    for (const FString& S : Shots) ShotList.Add(MakeShared<FJsonValueString>(S));
    O->SetArrayField(TEXT("shots"), ShotList);

    IFileManager::Get().MakeDirectory(*Run.OutDir, true);
    FFileHelper::SaveStringToFile(TicksCsv, *FPaths::Combine(Run.OutDir, TEXT("ticks.csv")));
    FFileHelper::SaveStringToFile(FramesCsv, *FPaths::Combine(Run.OutDir, TEXT("frames.csv")));
    const FString Summary = PrintJson(O);
    FFileHelper::SaveStringToFile(Summary, *FPaths::Combine(Run.OutDir, TEXT("summary.json")));
    GLastResult = O;
    UE_LOG(LogUCWalkSpike, Display, TEXT("WALK_SPIKE_END label=%s reason=%s ticks=%lld root_us_p99=%.1f obs_a_mm_p99=%.2f obs_a_mm_max=%.2f obs_h_mm_max=%.2f switches=%lld stale_applied=%lld,%lld out=%s"),
           *Run.Label, *EndReason, TickIndex + 1, Percentile(Root, 99), Percentile(ErrA, 99), Percentile(ErrA, 100), Percentile(ErrH, 100), Frames.Switches, ObserverA.StaleApplied,
           ObserverB.StaleApplied, *Run.OutDir);
}

void AUCWalkSpikeFixture::Finish(const TCHAR* Why)
{
    if (!bRunning) return;
    bRunning = false;
    EndReason = Why;
    WriteResults();
    SetActorTickEnabled(false);
    if (PostTick.IsTickFunctionRegistered()) PostTick.UnRegisterTickFunction();
    if (ASCFirstPersonCharacter* C = Walker.Get())
    {
        C->RemoveTickPrerequisiteActor(this);
        C->SetMoveInput(FVector::ZeroVector);
    }
    if (Run.FixedFps > 0)
    {
        FApp::SetFixedDeltaTime(FixedDeltaWas);
        FApp::SetUseFixedTimeStep(bFixedWas);
    }
    if (bDynResPaused && GEngine) GEngine->ResumeDynamicResolution();
    bDynResPaused = false;
    ShowScene();
    Destroy();
}

void AUCWalkSpikeFixture::EndPlay(const EEndPlayReason::Type Reason)
{
    if (bRunning) Finish(TEXT("end_play"));
    ShowScene(); // a start that failed after hiding the scene, or an end without Finish
    if (PostTick.IsTickFunctionRegistered()) PostTick.UnRegisterTickFunction();
    Super::EndPlay(Reason);
}

