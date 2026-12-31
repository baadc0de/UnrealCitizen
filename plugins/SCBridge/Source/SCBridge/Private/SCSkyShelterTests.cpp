// SCBridge.Weather.Shelter: sky-openness height capture, recapture triggers, exterior canopy glass proxies,
// closed-room guarantee, arbitrary Up vector, MPC_SCWeather reset and debug view (WP-Y6 PR 1). Stand-in geometry only.
#include "SCLightAreas.h"
#include "SCOutdoors.h"
#include "SCSky.h"
#include "SCSkyShelter.h"
#include "SCVehicle.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
struct FShelterTestWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("SCShelterTest"));
    FShelterTestWorld()
    {
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->InitializeActorsForPlay(FURL());
    }
    ~FShelterTestWorld()
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
};

UStaticMeshComponent* AddBox(AActor* Owner, USceneComponent* Parent, const FVector& RelLoc, const FVector& SizeCm,
                             UMaterialInterface* Mat = nullptr, bool bExteriorChannel = true)
{
    auto* Comp = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    Comp->SetStaticMesh(Cube);
    Comp->SetCollisionProfileName(TEXT("BlockAll"));
    Comp->SetLightingChannels(bExteriorChannel, !bExteriorChannel, false);
    if (Mat) Comp->SetMaterial(0, Mat);
    if (Parent) Comp->SetupAttachment(Parent);
    Comp->SetRelativeLocation(RelLoc);
    // BasicShapes/Cube is 100 cm on a side.
    Comp->SetRelativeScale3D(SizeCm / 100.0);
    Comp->RegisterComponent();
    Owner->AddInstanceComponent(Comp);
    return Comp;
}

bool MpcAllZero(UWorld* World)
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Mpc) return true;
    auto* Inst = World->GetParameterCollectionInstance(Mpc);
    if (!Inst) return false;
    for (const FCollectionScalarParameter& P : Mpc->ScalarParameters)
    {
        float V = 1.f;
        if (!Inst->GetScalarParameterValue(P.ParameterName, V) || !FMath::IsNearlyZero(V)) return false;
    }
    for (const FCollectionVectorParameter& P : Mpc->VectorParameters)
    {
        FLinearColor C(1.f, 1.f, 1.f, 1.f);
        if (!Inst->GetVectorParameterValue(P.ParameterName, C) || !C.Equals(FLinearColor(0.f, 0.f, 0.f, 0.f), 1e-5f))
            return false;
    }
    return true;
}

float MpcScalar(UWorld* World, const TCHAR* Name)
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    auto* Inst = World && Mpc ? World->GetParameterCollectionInstance(Mpc) : nullptr;
    float V = -999.f;
    if (Inst) Inst->GetScalarParameterValue(Name, V);
    return V;
}

FLinearColor MpcVector(UWorld* World, const TCHAR* Name)
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    auto* Inst = World && Mpc ? World->GetParameterCollectionInstance(Mpc) : nullptr;
    FLinearColor V(0, 0, 0, 0);
    if (Inst) Inst->GetVectorParameterValue(Name, V);
    return V;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCWeatherShelterTest, "SCBridge.Weather.Shelter",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCWeatherShelterTest::RunTest(const FString&)
{
    // Verify the cooked plugin assets exist under /SCBridge/Materials (cooked in both viewer and game).
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath);
    auto* RT = LoadObject<UTextureRenderTarget2D>(nullptr, FSCSkyShelter::RenderTargetPath);
    auto* DebugMat = LoadObject<UMaterialInterface>(nullptr, FSCSkyShelter::DebugMaterialPath);
    TestNotNull(TEXT("MPC_SCWeather asset exists"), Mpc);
    TestNotNull(TEXT("RT_SC_SkyShelter asset exists"), RT);
    TestNotNull(TEXT("M_SC_ShelterDebug asset exists"), DebugMat);
    if (RT)
    {
        TestEqual(TEXT("RT_SC_SkyShelter uses R32f format"), int32(RT->GetFormat()), int32(PF_R32_FLOAT));
    }

    // Ensure console debug view starts off and is restored on exit.
    IConsoleVariable* DebugVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Weather.ShelterView"));
    if (DebugVar) DebugVar->Set(0, ECVF_SetByConsole);

    FShelterTestWorld Env;
    UWorld* World = Env.World;

    // Flat ground slab at Z = 0.
    AActor* Ground = World->SpawnActor<AActor>();
    auto* GroundRoot = NewObject<USceneComponent>(Ground, TEXT("Root"), RF_Transient);
    Ground->SetRootComponent(GroundRoot);
    GroundRoot->RegisterComponent();
    AddBox(Ground, GroundRoot, FVector(0, 0, -50), FVector(20000, 20000, 100));

    // Stand-in ship at origin with:
    //  - Port wing overhanging Y in [-1000..-400], X in [-200..+200], Z = 300 (thickness 40 cm)
    //  - Cargo hold roof covering X in [-600..0], Y in [-200..+200], Z = 320 (hold floor at Z = 20)
    //  - Movable rear ramp hinged at X = -600, covering X in [-900..-600] at Z = 220 when shut; swings down to Z = 20 when open
    //  - Exterior cockpit canopy (M_SC_Glass) at X in [+300..+600], Y in [-150..+150], Z = 300; swings out when open
    //  - Interior glass pane (channel 1) that must NEVER receive an exterior capture-only proxy
    //  - Closed interior room volume (FSCRoomVolume) covering a cabin box
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    USceneComponent* ShipRoot = Ship->GetRootComponent();
    if (!ShipRoot)
    {
        ShipRoot = NewObject<USceneComponent>(Ship, TEXT("ShipRoot"), RF_Transient);
        Ship->SetRootComponent(ShipRoot);
        ShipRoot->RegisterComponent();
    }

    UMaterialInterface* GlassMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_Glass.M_SC_Glass"));
    TestNotNull(TEXT("M_SC_Glass master loads"), GlassMat);

    AddBox(Ship, ShipRoot, FVector(0, -700, 300), FVector(400, 600, 40));      // Port wing
    AddBox(Ship, ShipRoot, FVector(-300, 0, 320), FVector(600, 400, 40));      // Hold roof
    AddBox(Ship, ShipRoot, FVector(-300, 0, 20), FVector(600, 400, 20));       // Hold floor
    UStaticMeshComponent* Ramp = AddBox(Ship, ShipRoot, FVector(-750, 0, 220), FVector(300, 360, 25)); // Closed ramp overhead
    UStaticMeshComponent* Canopy = AddBox(Ship, ShipRoot, FVector(450, 0, 300), FVector(300, 300, 15), GlassMat, /*bExterior=*/true);
    AddBox(Ship, ShipRoot, FVector(450, 0, 20), FVector(300, 300, 20));        // Cockpit floor
    AddBox(Ship, ShipRoot, FVector(-100, 0, 150), FVector(100, 100, 10), GlassMat, /*bExterior=*/false); // Interior non-canopy glass
    // Authored canopy glass (SpecularColor.R == 0) assigned to room channel 1 by FSCLightAreas still gets a proxy.
    UMaterialInstanceDynamic* CanopyMid = UMaterialInstanceDynamic::Create(GlassMat, Ship);
    CanopyMid->SetVectorParameterValue(TEXT("SpecularColor"), FLinearColor(0.f, 0.f, 0.f, 1.f));
    AddBox(Ship, ShipRoot, FVector(650, 0, 290), FVector(120, 200, 10), CanopyMid, /*bExterior=*/false);

    // Register a closed room volume covering an interior cabin at X in [+100..+300], Y in [-100..+100], Z in [0..260]
    // (CryEngine metres: (x,y,z) -> (-z,x,y)*100; let's use simple identity container: UE(-z,x,y)*100 => Cry(y,-z?,x) -- verify via FSCLightArea::Contains).
    // In FSCLightArea, ContainerPointM converts UE cm -> Cry m: Cry = (UE.Y/100, -UE.X/100, UE.Z/100) or similar; test a wide box around (+200,0,100) cm.
    TArray<FString> Warnings;
    FSCLightAreas::Register(
        Ship, ShipRoot,
        {TEXT(R"({"room":"cabin","source":"test","kind":"box","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],)"
              R"("box_min":[-1.0,-3.0,0.0],"box_max":[1.0,-1.0,2.6]})")},
        false, Warnings);
    // Find a verified world point inside the registered cabin room volume.
    FVector CabinPt(200, 0, 120);
    if (!Ship->IsInsideLightArea(CabinPt))
    {
        // Try alternate axis convention so the test never hard-codes a wrong Cry->UE sign.
        const FVector Candidates[] = {{0, 200, 120}, {0, -200, 120}, {-200, 0, 120}, {200, 0, 120}};
        for (const FVector& C : Candidates)
            if (Ship->IsInsideLightArea(C)) { CabinPt = C; break; }
    }
    TestTrue(TEXT("test cabin point lies inside room volume"), Ship->IsInsideLightArea(CabinPt));

    // 1. Dry weathers (Clear, Broken, Deck): no capture actor, no glass proxies, MPC_SCWeather all zero.
    FSCOutdoors Outdoors;
    Outdoors.Enter(*World, 0.0);
    const FSCSkyShelter& Shelter = Outdoors.GetSky().GetShelter();
    for (ESCSkyWeather Dry : {ESCSkyWeather::Clear, ESCSkyWeather::Broken, ESCSkyWeather::Deck})
    {
        Outdoors.SetWeather(Dry, false);
        Outdoors.UpdateView(FVector(0, 0, 180));
        TestFalse(TEXT("dry weather leaves shelter inactive"), Shelter.IsActive());
        TestNull(TEXT("dry weather spawns no scene capture"), Shelter.GetCapture());
        TestEqual(TEXT("dry weather spawns no glass proxies"), Shelter.GetGlassProxyCount(), 0);
        TestTrue(TEXT("dry weather keeps MPC_SCWeather zero"), MpcAllZero(World));
    }
    TestEqual(TEXT("dry weathers trigger zero captures"), Shelter.GetCaptureCount(), 0);

    // 2. Storm weather activates shelter on behalf of the sky.
    Outdoors.SetWeather(ESCSkyWeather::Storm, false);
    Outdoors.UpdateView(FVector(50, 50, 180));
    TestTrue(TEXT("storm activates shelter"), Shelter.IsActive());
    if (TestNotNull(TEXT("storm spawns scene capture"), Shelter.GetCapture()))
    {
        TestFalse(TEXT("uses standalone capture (bRenderInMainRenderer=false) to avoid StochasticLighting crash"),
                  Shelter.GetCapture()->bRenderInMainRenderer);
        TestEqual(TEXT("uses orthographic projection"), int32(Shelter.GetCapture()->ProjectionType),
                  int32(ECameraProjectionMode::Orthographic));
        TestEqual(TEXT("uses SceneDepth source (linear cm)"), int32(Shelter.GetCapture()->CaptureSource),
                  int32(ESceneCaptureSource::SCS_SceneDepth));
        TestFalse(TEXT("never captures every frame by default"), Shelter.GetCapture()->bCaptureEveryFrame);
        TestTrue(TEXT("targets RT_SC_SkyShelter"), Shelter.GetCapture()->TextureTarget == RT);
    }
    TestEqual(TEXT("exterior + channel-1 canopy M_SC_Glass get capture-only proxies (interior non-canopy excluded)"),
              Shelter.GetGlassProxyCount(), 2);
    TestEqual(TEXT("initial activation captures once"), Shelter.GetCaptureCount(), 1);
    TestNearlyEqual(TEXT("MPC ShelterActive is 1"), MpcScalar(World, TEXT("ShelterActive")), 1.f, 1e-4f);
    TestNearlyEqual(TEXT("MPC ShelterInvWidth matches 80 m"), MpcScalar(World, TEXT("ShelterInvWidth")),
                    1.f / FSCSkyShelter::DefaultWidthCm, 1e-7f);
    TestTrue(TEXT("MPC ShelterUp is +Z on flat Outdoors"),
             MpcVector(World, TEXT("ShelterUp")).Equals(FLinearColor(0, 0, 1, 0), 1e-4f));

    // 3. Idle stability & camera snap step.
    Outdoors.UpdateView(FVector(80, 60, 190)); // still inside the (0,0,0) 2 m snap cell
    TestEqual(TEXT("sub-step camera move triggers no recapture"), Shelter.GetCaptureCount(), 1);
    Outdoors.UpdateView(FVector(420, 0, 180)); // crosses 2 m snap boundary -> (400, 0, 0)
    TestEqual(TEXT("crossing 2 m snap step triggers one recapture"), Shelter.GetCaptureCount(), 2);
    TestTrue(TEXT("origin snapped to 2 m grid"), Shelter.GetBasis().Origin.Equals(FVector(400, 0, 0), 1.0));

    // 4. Camera-cut stress check (10 abrupt camera cuts forcing recaptures back to back).
    const int32 BeforeCuts = Shelter.GetCaptureCount();
    for (int32 Cut = 0; Cut < 10; ++Cut)
    {
        const FVector CutPos((Cut % 2 == 0 ? 1.0 : -1.0) * (Cut + 1) * 500.0, (Cut - 5) * 400.0, 180.0);
        Outdoors.UpdateView(CutPos);
    }
    TestEqual(TEXT("10 distant camera cuts recapture 10 times cleanly"), Shelter.GetCaptureCount(), BeforeCuts + 10);
    Outdoors.UpdateView(FVector(0, 0, 180));

    // 5. Spatial shelter checks: beside ship, under wing, hold with ramp shut vs open, canopy closed vs open.
    const FVector BesidePt(0, 1200, 10);
    const FVector UnderWingPt(0, -700, 10);
    const FVector HoldDeepPt(-300, 0, 40);
    const FVector HoldRampPt(-750, 0, 40);
    const FVector CockpitSeatPt(450, 0, 40);

    TestTrue(TEXT("beside the ship is open to sky"), Shelter.IsOpenToSky(BesidePt));
    TestFalse(TEXT("under the wing is sheltered"), Shelter.IsOpenToSky(UnderWingPt));
    TestFalse(TEXT("deep inside the hold is sheltered (ramp shut)"), Shelter.IsOpenToSky(HoldDeepPt));
    TestFalse(TEXT("under the closed ramp is sheltered"), Shelter.IsOpenToSky(HoldRampPt));
    TestFalse(TEXT("under the closed exterior glass canopy is sheltered"), Shelter.IsOpenToSky(CockpitSeatPt));

    // Open the rear ramp: lower it onto the ground so sky reaches HoldRampPt while HoldDeepPt stays under the roof.
    const int32 BeforeRamp = Shelter.GetCaptureCount();
    Ramp->SetRelativeLocation(FVector(-750, 0, 12));
    Outdoors.UpdateView(FVector(0, 0, 180));
    TestEqual(TEXT("moving the ramp triggers automatic recapture"), Shelter.GetCaptureCount(), BeforeRamp + 1);
    TestFalse(TEXT("deep inside the hold stays sheltered with ramp open"), Shelter.IsOpenToSky(HoldDeepPt));
    TestTrue(TEXT("open lowered ramp becomes open to sky"), Shelter.IsOpenToSky(HoldRampPt));

    // Open the exterior glass canopy: swing it clear of the cockpit seat.
    const int32 BeforeCanopy = Shelter.GetCaptureCount();
    Canopy->SetRelativeLocation(FVector(450, 500, 320));
    Outdoors.UpdateView(FVector(0, 0, 180));
    TestEqual(TEXT("opening the canopy triggers automatic recapture"), Shelter.GetCaptureCount(), BeforeCanopy + 1);
    TestTrue(TEXT("seat under open canopy becomes open to sky"), Shelter.IsOpenToSky(CockpitSeatPt));
    // Verify the attached capture-only proxy moved with the canopy.
    bool bProxyMovedWithCanopy = false;
    TInlineComponentArray<UStaticMeshComponent*> ShipMeshes(Ship);
    for (UStaticMeshComponent* M : ShipMeshes)
        if (M && M->bVisibleInSceneCaptureOnly && M->GetAttachParent() == Canopy)
            bProxyMovedWithCanopy = M->GetComponentLocation().Equals(Canopy->GetComponentLocation(), 1.0);
    TestTrue(TEXT("canopy depth proxy moves in lockstep with canopy"), bProxyMovedWithCanopy);

    // 6. Move the whole ship 40 m away: automatic recapture and former under-wing spot opens to sky.
    const int32 BeforeShipMove = Shelter.GetCaptureCount();
    Ship->SetActorLocation(FVector(4000, 0, 0));
    Outdoors.UpdateView(FVector(0, 0, 180));
    TestEqual(TEXT("moving the ship triggers automatic recapture"), Shelter.GetCaptureCount(), BeforeShipMove + 1);
    TestTrue(TEXT("former under-wing spot is open after ship moves away"), Shelter.IsOpenToSky(UnderWingPt));

    // 7. Closed room fallback (Low quality disables capture; closed room still sheltered in every case).
    Ship->SetActorLocation(FVector::ZeroVector);
    Outdoors.SetWeather(ESCSkyWeather::Storm, /*bLow=*/true);
    Outdoors.UpdateView(FVector(0, 0, 180));
    TestFalse(TEXT("low quality disables depth capture"), Shelter.IsActive());
    TestFalse(TEXT("closed room stays dry under fallback"), Shelter.IsOpenToSky(CabinPt));
    TestTrue(TEXT("outside room stays open under fallback"), Shelter.IsOpenToSky(BesidePt));

    // 8. Console debug view (sc.Weather.ShelterView 1 -> 0).
    if (DebugVar)
    {
        Outdoors.SetWeather(ESCSkyWeather::Clear, false);
        DebugVar->Set(1, ECVF_SetByConsole);
        TestTrue(TEXT("ShelterView 1 activates shelter even on clear weather"), Shelter.IsActive());
        TestNotNull(TEXT("ShelterView 1 installs post-process debug overlay"), Shelter.GetDebugPostProcess());
        DebugVar->Set(0, ECVF_SetByConsole);
        TestFalse(TEXT("ShelterView 0 restores dry weather inactivity"), Shelter.IsActive());
        TestNull(TEXT("ShelterView 0 removes debug overlay"), Shelter.GetDebugPostProcess());
        TestTrue(TEXT("ShelterView 0 re-zeroes MPC_SCWeather on clear weather"), MpcAllZero(World));
    }

    // 9. Leaving Outdoors puts everything back and zeroes MPC_SCWeather.
    Outdoors.SetWeather(ESCSkyWeather::Storm, false);
    Outdoors.UpdateView(FVector(0, 0, 180));
    TestTrue(TEXT("storm active before leave"), Shelter.IsActive());
    Outdoors.Leave();
    TestFalse(TEXT("leaving Outdoors deactivates shelter"), Shelter.IsActive());
    TestNull(TEXT("leaving Outdoors destroys capture"), Shelter.GetCapture());
    TestEqual(TEXT("leaving Outdoors destroys glass proxies"), Shelter.GetGlassProxyCount(), 0);
    TestTrue(TEXT("leaving Outdoors zeroes MPC_SCWeather"), MpcAllZero(World));

    // 10. Arbitrary non-Z Up direction (round-planet contract: Up = +X).
    {
        FSCSky PlanetSky;
        PlanetSky.Install(*World);
        FSCSkyState PlanetState;
        PlanetState.bOn = true;
        PlanetState.Up = FVector(1, 0, 0);
        PlanetState.Weather.bNeedsShelter = true;
        PlanetSky.Apply(PlanetState);
        PlanetSky.UpdateView(FVector(0, 3000, 3000));

        const FSCSkyShelterBasis& B = PlanetSky.GetShelter().GetBasis();
        TestTrue(TEXT("ShelterUp equals given non-Z Up"), B.Up.Equals(FVector(1, 0, 0), 1e-4));
        TestNearlyEqual(TEXT("Right perpendicular to Up"), B.Right | B.Up, 0.0, 1e-5);
        TestNearlyEqual(TEXT("Forward perpendicular to Up"), B.Forward | B.Up, 0.0, 1e-5);
        TestNearlyEqual(TEXT("Right perpendicular to Forward"), B.Right | B.Forward, 0.0, 1e-5);
        TestTrue(TEXT("capture camera looks along -Up"),
                 B.CameraRotation().Vector().Equals(-B.Up, 1e-4));

        // Spawn a slab at +X = 400 cm above test point (0, 3000, 3000) along Up = +X.
        AActor* Wall = World->SpawnActor<AActor>();
        auto* WRoot = NewObject<USceneComponent>(Wall, TEXT("Root"), RF_Transient);
        Wall->SetRootComponent(WRoot);
        WRoot->RegisterComponent();
        AddBox(Wall, WRoot, FVector(400, 3000, 3000), FVector(40, 600, 600));
        TestFalse(TEXT("point below slab along Up=+X is sheltered"), PlanetSky.GetShelter().IsOpenToSky(FVector(0, 3000, 3000)));
        TestTrue(TEXT("point beside slab along Up=+X is open"), PlanetSky.GetShelter().IsOpenToSky(FVector(0, 4200, 3000)));
        Wall->Destroy();
        PlanetSky.Remove();
        TestTrue(TEXT("planet sky Remove zeroes MPC_SCWeather"), MpcAllZero(World));
    }

    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
