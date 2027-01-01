// SCBridge.Weather.Rain: rain amount per weather and cross-fade, off=free when dry/Low/hangar, world-space drop
// wrapping invariance across sub-cell and multi-cell moves, flight-speed streak blend & clamped length, field bounds,
// and cooked precipitation material assets (WP-Y6 PR 3a).
#include "SCOutdoors.h"
#include "SCSky.h"
#include "SCSkyPrecip.h"
#include "SCSkyShelter.h"
#include "SCVehicle.h"
#include "SCViewerSettings.h"
#include "Components/PostProcessComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#if WITH_EDITOR
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionCustom.h"
#endif
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
struct FPrecipTestWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("SCPrecipTest"));
    FPrecipTestWorld()
    {
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->InitializeActorsForPlay(FURL());
    }
    ~FPrecipTestWorld()
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
};

FLinearColor PrecipMpcVector(UWorld* World, const TCHAR* Name)
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    auto* Inst = World && Mpc ? World->GetParameterCollectionInstance(Mpc) : nullptr;
    FLinearColor V(0.f, 0.f, 0.f, 0.f);
    if (Inst) Inst->GetVectorParameterValue(Name, V);
    return V;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCWeatherMovingCabinTest, "SCBridge.Weather.MovingCabin",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCWeatherMovingCabinTest::RunTest(const FString&)
{
    FPrecipTestWorld Scene;
    auto* Ship = Scene.World->SpawnActor<ASCVehicle>();
    auto* Anchor = NewObject<USceneComponent>(Ship);
    Anchor->SetupAttachment(Ship->GetRootComponent());
    Anchor->RegisterComponent();
    FSCLightArea& Area = Ship->LightAreas.AddDefaulted_GetRef();
    Area.Anchor = Anchor;
    Area.AnchorToContainer = FScaleMatrix(0.01);
    const auto AddRoom = [&](const TCHAR* Id, const FVector& Min, const FVector& Max) {
        FSCRoomVolume& Room = Area.Volumes.AddDefaulted_GetRef();
        Room.Room = Id;
        Room.Min = Min;
        Room.Max = Max;
    };
    AddRoom(TEXT("Hold"), FVector(-8, -3, -2), FVector(0, 3, 2));
    AddRoom(TEXT("Bridge"), FVector(0.15, -2, -1), FVector(4, 2, 2));
    Ship->Doors.AddDefaulted_GetRef().OpenTag = TEXT("Open");
    Ship->Doors[0].CloseTag = TEXT("Close");
    Ship->Doors[0].Fragment = TEXT("bulkhead");
    Ship->ShipDoors.AddDefaulted_GetRef().Aperture = FBox(FVector(0, -60, -70), FVector(15, 60, 70));
    Ship->RecordDoorState(0, false);
    Ship->Doors.AddDefaulted_GetRef().Fragment = TEXT("ramp");
    Ship->ShipDoors.AddDefaulted_GetRef().Aperture = FBox(FVector(-806, -130, -120), FVector(-794, 130, 120));
    Ship->RecordDoorState(1, true);
    Ship->Doors.AddDefaulted_GetRef().Fragment = TEXT("canopy");
    Ship->ShipDoors.AddDefaulted_GetRef().Aperture = FBox(FVector(200, -75, 197), FVector(325, 75, 203));
    Ship->RecordDoorState(2, true);
    auto* Trim = NewObject<UBoxComponent>(Ship);
    Trim->SetupAttachment(Ship->GetRootComponent());
    Trim->InitBoxExtent(FVector(6500, 3000, 1100));
    Trim->RegisterComponent();

    FSCSky Sky;
    Sky.Install(*Scene.World);
    FSCSkyPrecip& Precip = Sky.GetPrecip();
    FSCSkyShelter& Shelter = Sky.GetShelter();
    FSCSkyState State;
    State.bOn = true;
    State.Weather.RainIntensity = 1.f;
    State.Weather.bNeedsShelter = true;
    Sky.Apply(State);
    Shelter.UpdateView(FVector(-100, 0, 0), 1.0, true);
    const int32 CaptureCount = Shelter.GetCaptureCount();
    TestTrue(TEXT("a shelter capture exists before the ship moves"), CaptureCount > 0);
    const FTransform CapturedPose = Ship->GetActorTransform();
    const FVector Origin = Shelter.GetBasis().Origin;
#if WITH_EDITOR
    for (const TCHAR* Path : {FSCSkyPrecip::PrecipMaterialPath, FSCSkyPrecip::SplashMaterialPath})
    {
        const auto* Master = LoadObject<UMaterial>(nullptr, Path);
        if (!TestNotNull(TEXT("saved precipitation material"), Master)) return false;
        const auto& Expressions = Master->GetPartial<FMaterialBuildData>().GetExpressionCollection().Expressions;
        TestTrue(TEXT("the saved shader clips displaced pixels"), Expressions.ContainsByPredicate([](const UMaterialExpression* Expression) {
            const auto* Custom = Cast<UMaterialExpressionCustom>(Expression);
            return Custom && Custom->Code.Contains(TEXT("GetTranslatedWorldPosition(Parameters)")) &&
                Custom->Code.Contains(TEXT("CabinGeometry.Load")) &&
                Custom->Code.Contains(TEXT("dot(hull, CabinShelterX)"));
        }));
    }
#endif
    const auto CheckView = [&](double Time, const FVector& EyeLocal, int32 Rooms) {
        const FTransform Pose = Ship->GetActorTransform();
        const FVector Eye = Pose.TransformPosition(EyeLocal);
        Precip.UpdateView(Eye, Time);
        for (auto* Mesh : {Precip.GetRainMeshComponent(), Precip.GetSplashMeshComponent()})
        {
            if (!TestNotNull(TEXT("precipitation mesh"), Mesh)) continue;
            auto* Mid = CastChecked<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
            TestEqual(TEXT("only rooms reached through interior doors are uploaded"),
                      Mid->K2_GetScalarParameterValue(TEXT("CabinSegments")), float(Rooms));
            const FLinearColor Up = Mid->K2_GetVectorParameterValue(TEXT("CabinShelterUp"));
            if (!Rooms) TestEqual(TEXT("outside the cabin the normal shelter map is enough"), Up.A, 0.f);
            if (!Rooms) continue;
            auto* Geometry = Cast<UTexture2D>(Mid->K2_GetTextureParameterValue(TEXT("CabinGeometry")));
            if (!TestNotNull(TEXT("runtime room geometry"), Geometry)) continue;
            auto& Bulk = Geometry->GetPlatformData()->Mips[0].BulkData;
            const auto* Data = static_cast<const FLinearColor*>(Bulk.LockReadOnly());
            if (!TestNotNull(TEXT("uploaded box records"), Data)) { Bulk.Unlock(); continue; }
            const auto Dot = [](const FVector& P, const FLinearColor& Row) {
                return (P | FVector(Row.R, Row.G, Row.B)) + Row.A;
            };
            const auto HullMetres = [&](const FVector& Local) {
                const FVector Delta = Pose.TransformPosition(Local) - Eye;
                return FVector(Dot(Delta, Mid->K2_GetVectorParameterValue(TEXT("CabinX"))),
                               Dot(Delta, Mid->K2_GetVectorParameterValue(TEXT("CabinY"))),
                               Dot(Delta, Mid->K2_GetVectorParameterValue(TEXT("CabinZ"))));
            };
            const auto Inside = [&](const FVector& Local) {
                const FVector ShipM = HullMetres(Local);
                for (int32 I = 0; I < Rooms; ++I)
                {
                    const FLinearColor* Segment = Data + I * 5;
                    const FVector P(Dot(ShipM, Segment[0]), Dot(ShipM, Segment[1]), Dot(ShipM, Segment[2]));
                    const FBox Bounds(FVector(Segment[3].R, Segment[3].G, Segment[3].B),
                                      FVector(Segment[4].R, Segment[4].G, Segment[4].B));
                    if (Bounds.IsInsideOrOn(P)) return true;
                }
                return false;
            };
            TestTrue(TEXT("the occupied room clips at the current pose"), Inside(EyeLocal + FVector(0, 10, 15)));
            TestEqual(TEXT("an open bulkhead shares the adjoining room"), Inside(FVector(200, 0, 90)), Rooms == 2 || EyeLocal.X > 15);
            TestFalse(TEXT("past the open ramp"), Inside(FVector(-830, 0, 90)));
            TestFalse(TEXT("above the cockpit"), Inside(FVector(270, 0, 225)));
            TestFalse(TEXT("past the nose"), Inside(FVector(440, 0, 90)));
            TestFalse(TEXT("beside the wing"), Inside(FVector(270, 345, 90)));
            if (Rooms == 2)
            {
                TestEqual(TEXT("both fields reproject to the last captured ship pose"), Up.A, 1.f);
                const FBox CapturedRoof(FVector(155, -210, 180), FVector(465, 210, 180));
                const auto UnderCapturedRoof = [&](const FVector& Local) {
                    const FVector ShipM = HullMetres(Local);
                    const FVector Lookup(Dot(ShipM, Mid->K2_GetVectorParameterValue(TEXT("CabinShelterX"))),
                                         Dot(ShipM, Mid->K2_GetVectorParameterValue(TEXT("CabinShelterY"))),
                                         Dot(ShipM, Mid->K2_GetVectorParameterValue(TEXT("CabinShelterZ"))));
                    TestTrue(TEXT("lookup follows the captured pose through translation and roll"),
                        Lookup.Equals(CapturedPose.TransformPosition(Local) - Origin, 0.02));
                    const FVector SetOnMap = Lookup + Origin;
                    return CapturedRoof.IsInsideXY(SetOnMap) && SetOnMap.Z < CapturedRoof.Max.Z;
                };
                const FVector Frame(440, 0, 90);
                TestTrue(TEXT("the moved frame would miss the stale roof without reprojection"),
                    !CapturedRoof.IsInsideXY(Pose.TransformPosition(Frame)));
                TestFalse(TEXT("the frame is outside the clip volume"), Inside(Frame));
                TestTrue(TEXT("the stale depth still shelters the moved frame"), UnderCapturedRoof(Frame));
                TestFalse(TEXT("the ramp opening still passes precipitation"), UnderCapturedRoof(FVector(-830, 0, 90)));
                TestFalse(TEXT("above the open canopy still passes precipitation"), UnderCapturedRoof(FVector(270, 0, 225)));
                TestFalse(TEXT("beside the nose still passes precipitation"), UnderCapturedRoof(FVector(440, 345, 90)));
            }
            Bulk.Unlock();
        }
    };
    CheckView(1.0, FVector(-100, 0, 0), 1);
    Ship->RecordDoorState(0, true);
    Ship->SetActorLocationAndRotation(FVector(1000, 300, 1200), FRotator(14, -20, 40));
    CheckView(1.0 + 1.0 / 60.0, FVector(-100, 0, 0), 2);
    TestEqual(TEXT("the moved view still uses the earlier capture"), Shelter.GetCaptureCount(), CaptureCount);
    Ship->RecordDoorState(0, false);
    Ship->RecordDoorState(2, false);
    CheckView(1.1, FVector(270, 0, 100), 1);
    Ship->RecordDoorState(2, true);
    CheckView(1.2, FVector(270, 0, 100), 1);
    CheckView(1.3, FVector(270, 0, 250), 0);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCWeatherRainTest, "SCBridge.Weather.Rain",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCWeatherRainTest::RunTest(const FString&)
{
    struct FRestoreRainState
    {
        TOptional<float> PrevRain = FSCSkyPrecip::GetRainOverride();
        TOptional<float> PrevWet = FSCSkyShelter::GetWetnessOverride();
        IConsoleVariable* DropsVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Weather.RainDrops"));
        IConsoleVariable* FxVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.EffectsQuality"));
        int32 PrevDrops = DropsVar ? DropsVar->GetInt() : -1;
        int32 PrevFx = FxVar ? FxVar->GetInt() : 3;
        ~FRestoreRainState()
        {
            FSCSkyPrecip::SetRainOverride(PrevRain);
            FSCSkyShelter::SetWetnessOverride(PrevWet);
            if (DropsVar) DropsVar->Set(PrevDrops, ECVF_SetByConsole);
            if (FxVar) FxVar->Set(PrevFx, ECVF_SetByConsole);
        }
    } Restore;
    FSCSkyPrecip::SetRainOverride({});
    FSCSkyShelter::SetWetnessOverride({});
    if (Restore.DropsVar) Restore.DropsVar->Set(-1, ECVF_SetByConsole);
    if (Restore.FxVar) Restore.FxVar->Set(3, ECVF_SetByConsole);

    // 1. Cooked plugin assets under /SCBridge/Materials (packaged-viewer ready, no WITH_EDITOR).
    auto* PrecipMat = LoadObject<UMaterialInterface>(nullptr, FSCSkyPrecip::PrecipMaterialPath);
    auto* SplashMat = LoadObject<UMaterialInterface>(nullptr, FSCSkyPrecip::SplashMaterialPath);
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath);
    TestNotNull(TEXT("M_SC_WeatherPrecip asset loads"), PrecipMat);
    TestNotNull(TEXT("M_SC_WeatherSplash asset loads"), SplashMat);
    if (TestNotNull(TEXT("MPC_SCWeather loads"), Mpc))
    {
        const bool bHasCamVel = Mpc->VectorParameters.ContainsByPredicate(
            [](const FCollectionVectorParameter& P) { return P.ParameterName == TEXT("WeatherCamVel"); });
        const bool bHasSkyAmb = Mpc->VectorParameters.ContainsByPredicate(
            [](const FCollectionVectorParameter& P) { return P.ParameterName == TEXT("WeatherSkyAmbient"); });
        TestTrue(TEXT("MPC_SCWeather has WeatherCamVel"), bHasCamVel);
        TestTrue(TEXT("MPC_SCWeather has WeatherSkyAmbient"), bHasSkyAmb);
    }

    // 1b. Sky ambient light for rain: positive in daylight storm, dimmer and warmer at sunset, strictly 0 at night and when sky is off.
    {
        FSCSkyState S;
        S.bOn = true;
        S.Clouds.Weather = ESCSkyWeather::Storm;
        S.ToSun = FSCOutdoors::ToSun(28.f, 135.f);
        const FLinearColor DayAmb = FSCSky::ComputeSkyAmbient(S, FSCSky::SunLux, 1.f, FLinearColor::White);
        S.ToSun = FSCOutdoors::ToSun(2.5f, 155.f);
        const FLinearColor SunsetAmb = FSCSky::ComputeSkyAmbient(S, FSCSky::SunLux, 1.f, FLinearColor::White);
        S.ToSun = FSCOutdoors::ToSun(-12.f, 155.f);
        const FLinearColor NightAmb = FSCSky::ComputeSkyAmbient(S, FSCSky::SunLux, 1.f, FLinearColor::White);
        S.bOn = false;
        S.ToSun = FSCOutdoors::ToSun(28.f, 135.f);
        const FLinearColor OffAmb = FSCSky::ComputeSkyAmbient(S, FSCSky::SunLux, 1.f, FLinearColor::White);
        TestTrue(TEXT("day storm sky ambient is positive"), DayAmb.R > 100.f && DayAmb.B >= DayAmb.R);
        TestTrue(TEXT("sunset sky ambient is positive, dimmer than day, and warmer"),
                 SunsetAmb.R > 1.f && SunsetAmb.R < DayAmb.R && SunsetAmb.R > SunsetAmb.B);
        TestTrue(TEXT("night storm sky ambient is strictly zero (never glows)"),
                 NightAmb.Equals(FLinearColor(0.f, 0.f, 0.f, 0.f), 1e-6f));
        TestTrue(TEXT("sky off ambient is strictly zero"), OffAmb.Equals(FLinearColor(0.f, 0.f, 0.f, 0.f), 1e-6f));
    }

    // 1c. Rain preset: ~9 m/s fall speed, 0.15-0.35 m standing streak length, dense first-30 m drop counts.
    {
        const FSCSkyPrecipStyle Rain = FSCSkyPrecipStyle::Rain();
        TestNearlyEqual(TEXT("rain fall speed is 9 m/s"), Rain.FallSpeedCmS, 900.f, 1e-3f);
        TestTrue(TEXT("standing rain streak sits in 15..35 cm"), Rain.LengthCm >= 18.f && Rain.LengthCm <= 30.f);
        TestTrue(TEXT("Epic drop count >= 12000 for storm density"), FSCSkyPrecip::ResolveDropCount(3, false) >= 12000);
    }

    // 2. Quality table drop counts (Low / quality 0 -> 0; Epic -> 4000) and sc.Weather.RainDrops override.
    TestEqual(TEXT("Low weather suppresses rain drops"), FSCSkyPrecip::ResolveDropCount(3, true), 0);
    TestEqual(TEXT("sg.EffectsQuality 0 gives 0 drops"), FSCSkyPrecip::ResolveDropCount(0, false), 0);
    TestTrue(TEXT("sg.EffectsQuality 1..4 increase drop count"),
             FSCSkyPrecip::ResolveDropCount(1, false) > 0 &&
                 FSCSkyPrecip::ResolveDropCount(2, false) >= FSCSkyPrecip::ResolveDropCount(1, false) &&
                 FSCSkyPrecip::ResolveDropCount(3, false) >= FSCSkyPrecip::ResolveDropCount(2, false) &&
                 FSCSkyPrecip::ResolveDropCount(4, false) >= FSCSkyPrecip::ResolveDropCount(3, false));
    if (Restore.DropsVar)
    {
        Restore.DropsVar->Set(1234, ECVF_SetByConsole);
        TestEqual(TEXT("sc.Weather.RainDrops overrides drop count"), FSCSkyPrecip::ResolveDropCount(3, false), 1234);
        TestEqual(TEXT("bLow still suppresses drops even with RainDrops set"), FSCSkyPrecip::ResolveDropCount(3, true), 0);
        Restore.DropsVar->Set(-1, ECVF_SetByConsole);
    }

    // 3. World-space wrapping invariance across sub-cell (< 1 cell) and multi-cell (> 1 cell) moves, plus 65,536 cm origin wrap.
    {
        const FVector Right(1, 0, 0), Forward(0, 1, 0), Up(0, 0, 1);
        const FVector VelB(396.0, 141.0, -1350.0);
        const double T = 12.345;
        const FVector Cam0(100.0, -250.0, 180.0);
        // Sub-cell move (73 cm, < 1024 cm) and multi-cell moves (17.4 m and 63.2 m, > 1024/2048/4096 cm).
        const FVector Moves[] = {
            FVector(73.0, -41.0, 19.0),
            FVector(1740.0, -1290.0, 620.0),
            FVector(-6320.0, 5410.0, -2100.0),
            FVector(65536.0, -65536.0, 65536.0),
        };
        for (int32 Shell = 0; Shell < 3; ++Shell)
        {
            const FVector B = FSCSkyPrecip::ShellBoxCm[Shell];
            // Every shell size must divide 65,536 cm cleanly so coarse LWC origin steps never shift a drop.
            for (int32 Axis = 0; Axis < 3; ++Axis)
            {
                const double Ratio = FSCSkyShelterBasis::OriginGridCm / B[Axis];
                TestNearlyEqual(FString::Printf(TEXT("shell %d axis %d divides 65536 cm"), Shell, Axis),
                                Ratio, FMath::RoundToDouble(Ratio), 1e-6);
            }
            const FVector Seed(0.371, 0.819, 0.549);
            const FVector W0 = FSCSkyPrecip::WrapDropWorldPosition(Seed, B, VelB, T, Cam0, Right, Forward, Up);
            for (const FVector& Move : Moves)
            {
                const FVector Cam1 = Cam0 + Move;
                const FVector W1 = FSCSkyPrecip::WrapDropWorldPosition(Seed, B, VelB, T, Cam1, Right, Forward, Up);
                // Every wrapped instance lies on the exact same world lattice W0 + k*B (k integer).
                // When W0 stays inside Cam1's half-box, W1 equals W0 to < 1e-3 cm (never dragged by walking).
                const FVector Diff = W1 - W0;
                for (int32 Axis = 0; Axis < 3; ++Axis)
                {
                    const double Steps = Diff[Axis] / B[Axis];
                    TestNearlyEqual(FString::Printf(TEXT("shell %d axis %d world lattice invariant"), Shell, Axis),
                                    Steps, FMath::RoundToDouble(Steps), 1e-5);
                    if (FMath::Abs(W0[Axis] - Cam1[Axis]) < 0.49 * B[Axis])
                        TestNearlyEqual(FString::Printf(TEXT("shell %d axis %d un-wrapped drop stays fixed in world"), Shell, Axis),
                                        W1[Axis], W0[Axis], 1e-3);
                }
            }
        }
    }

    // 4. Flight-speed streak blend and shutter-length cap, with a continuous stop.
    {
        float Blend = -1.f, Len = -1.f;
        FSCSkyPrecip::ComputeFlightStreak(0.f, 38.f, Blend, Len);
        TestNearlyEqual(TEXT("0 m/s has zero flight blend"), Blend, 0.f, 1e-5f);
        TestNearlyEqual(TEXT("0 m/s keeps base streak length"), Len, 38.f, 1e-4f);

        FSCSkyPrecip::ComputeFlightStreak(35.f, 38.f, Blend, Len);
        TestNearlyEqual(TEXT("35 m/s stays below 40 m/s start"), Blend, 0.f, 1e-5f);

        FSCSkyPrecip::ComputeFlightStreak(60.f, 38.f, Blend, Len);
        TestNearlyEqual(TEXT("60 m/s is halfway through 40..80 blend"), Blend, 0.5f, 1e-4f);
        TestNearlyEqual(TEXT("60 m/s blends to the shorter flight exposure"), Len, 50.5f, 1e-4f);

        FSCSkyPrecip::ComputeFlightStreak(80.f, 38.f, Blend, Len);
        TestNearlyEqual(TEXT("80 m/s reaches full flight blend"), Blend, 1.f, 1e-5f);

        FSCSkyPrecip::ComputeFlightStreak(150.f, 38.f, Blend, Len);
        TestNearlyEqual(TEXT("150 m/s reaches the rain shutter cap"), Len, FSCSkyPrecip::MaxFlightStreakCm, 1e-4f);

        FSCSkyPrecip::ComputeFlightStreak(200.f, 38.f, Blend, Len);
        TestNearlyEqual(TEXT("200 m/s cannot extend the streak"), Len, FSCSkyPrecip::MaxFlightStreakCm, 1e-4f);

        FSCSkyPrecip::ComputeFlightStreak(400.f, 38.f, Blend, Len);
        TestNearlyEqual(TEXT("400 m/s clamps cleanly at MaxFlightStreakCm"), Len, FSCSkyPrecip::MaxFlightStreakCm, 1e-4f);

        // Monotonic & continuous deceleration from 200 m/s -> 0 m/s (zero pop on stop).
        float PrevLen = FSCSkyPrecip::MaxFlightStreakCm;
        float MaxStep = 0.f;
        for (int32 S = 200; S >= 0; S -= 2)
        {
            FSCSkyPrecip::ComputeFlightStreak(float(S), 38.f, Blend, Len);
            TestTrue(TEXT("deceleration length is monotonic"), Len <= PrevLen + 1e-3f);
            MaxStep = FMath::Max(MaxStep, PrevLen - Len);
            PrevLen = Len;
        }
        TestTrue(TEXT("deceleration has no jump > 12 cm per 2 m/s step"), MaxStep <= 12.f);
    }

    // 5. Weather amounts, cross-fade, off=free when dry/Low/hangar, and field bounds hold every drop.
    FPrecipTestWorld Env;
    UWorld* World = Env.World;
    FSCOutdoors Outdoors;
    Outdoors.Enter(*World, 0.0);
    const FSCSkyPrecip& Precip = Outdoors.GetSky().GetPrecip();
    auto TickView = [&](const FVector& Pos, double TimeSec) {
        World->TimeSeconds = TimeSec;
        Outdoors.UpdateView(Pos);
    };

    // Dry weathers: Clear, Broken, Deck produce 0 rain and allocate nothing.
    for (ESCSkyWeather Dry : {ESCSkyWeather::Clear, ESCSkyWeather::Broken, ESCSkyWeather::Deck})
    {
        Outdoors.SetWeather(Dry, false);
        TickView(FVector(0, 0, 180), 0.0);
        TestNearlyEqual(TEXT("dry weather rain amount is 0"), Precip.GetEffectiveRainAmount(), 0.f, 1e-5f);
        TestFalse(TEXT("dry weather leaves precip inactive"), Precip.IsActive());
        TestNull(TEXT("dry weather spawns no precip actor"), Precip.GetActor());
        TestEqual(TEXT("dry weather holds 0 drops"), Precip.GetDropCount(), 0);
    }

    // Storm activates rain + splashes and aligns wind with cloud drift (0.014, 0.005).
    World->TimeSeconds = 10.0;
    Outdoors.SetWeather(ESCSkyWeather::Storm, false);
    TickView(FVector(100, 200, 180), 10.0);
    TestNearlyEqual(TEXT("storm rain amount is 1"), Precip.GetEffectiveRainAmount(), 1.f, 1e-4f);
    TestTrue(TEXT("storm activates precip"), Precip.IsActive());
    TestNotNull(TEXT("storm spawns precip actor"), Precip.GetActor());
    TestTrue(TEXT("storm allocates drops"), Precip.GetDropCount() > 0);
    TestTrue(TEXT("storm allocates splashes"), Precip.GetSplashCount() > 0);
    const FLinearColor Wind = PrecipMpcVector(World, TEXT("WeatherWind"));
    const FVector2D CloudDir = FVector2D(0.014, 0.005).GetSafeNormal();
    const FVector2D WindDir = FVector2D(Wind.R, Wind.G).GetSafeNormal();
    TestNearlyEqual(TEXT("rain wind aligns with cloud drift"), FVector2D::DotProduct(CloudDir, WindDir), 1.0, 1e-3);

    // Field bounds hold every wrapped drop across all 3 shells + max flight streak half-length.
    if (UStaticMeshComponent* RainComp = Precip.GetRainMeshComponent(); TestNotNull(TEXT("RainComp exists"), RainComp))
    {
        UStaticMesh* Mesh = RainComp->GetStaticMesh();
        if (TestNotNull(TEXT("RainMesh exists"), Mesh))
        {
            const FBox LocalBounds = Mesh->GetBounds().GetBox();
            const FVector Pad(FSCSkyPrecip::MaxFlightStreakCm * 0.5f);
            for (int32 Shell = 0; Shell < 3; ++Shell)
            {
                const FVector Half = FSCSkyPrecip::ShellBoxCm[Shell] * 0.5 + Pad;
                TestTrue(FString::Printf(TEXT("field bounds hold shell %d +max flight streak"), Shell),
                         LocalBounds.IsInsideOrOn(Half) && LocalBounds.IsInsideOrOn(-Half));
            }
        }
    }

    // Cross-fade: Storm -> Clear ramps RainIntensity smoothly from 1 to 0 over RainFadeDurationSec, then frees everything.
    TickView(FVector(100, 200, 180), 10.0 + FSCOutdoors::WetDurationSec * 0.5);
    const double FadeStart = 10.0 + FSCOutdoors::WetDurationSec * 0.5;
    Outdoors.SetWeather(ESCSkyWeather::Clear, false);
    TickView(FVector(100, 200, 180), FadeStart + FSCOutdoors::RainFadeDurationSec * 0.5);
    const float MidFade = Precip.GetEffectiveRainAmount();
    TestTrue(TEXT("cross-fade halfway is strictly between 0.2 and 0.8"), MidFade > 0.2f && MidFade < 0.8f);
    TestTrue(TEXT("precip stays active during cross-fade"), Precip.IsActive());
    TickView(FVector(100, 200, 180), FadeStart + FSCOutdoors::RainFadeDurationSec + 0.2);
    TestNearlyEqual(TEXT("cross-fade reaches 0"), Precip.GetEffectiveRainAmount(), 0.f, 1e-4f);
    TestFalse(TEXT("precip destroys actors once cross-fade ends"), Precip.IsActive());
    TestNull(TEXT("precip actor is null after fade out"), Precip.GetActor());

    // Low quality turns off rain drops immediately (0 actors, 0 memory).
    Outdoors.SetWeather(ESCSkyWeather::Storm, /*bLow=*/true);
    TickView(FVector(100, 200, 180), FadeStart + 10.0);
    TestFalse(TEXT("Low quality disables rain"), Precip.IsActive());
    TestEqual(TEXT("Low quality has 0 drops"), Precip.GetDropCount(), 0);

    // sc.Weather.Rain override works in Clear and resets cleanly with unset; Leave() (hangar) frees everything.
    Outdoors.SetWeather(ESCSkyWeather::Clear, false);
    TickView(FVector(100, 200, 180), FadeStart + 20.0);
    FSCSkyPrecip::SetRainOverride(0.65f);
    TestNearlyEqual(TEXT("Rain override forces 0.65 in Clear"), Precip.GetEffectiveRainAmount(), 0.65f, 1e-4f);
    TestTrue(TEXT("Rain override activates precip"), Precip.IsActive());
    TestTrue(TEXT("Rain override also activates shelter map"), Outdoors.GetSky().GetShelter().IsActive());

    // Camera velocity tracking during fast pass pushes WeatherCamVel into MPC_SCWeather.
    const double VelT = FadeStart + 21.0;
    for (int32 I = 0; I <= 20; ++I)
        TickView(FVector(100.0 + I * 300.0, 200.0, 180.0), VelT + I * 0.02); // 150 m/s along +X
    const FLinearColor CamVel = PrecipMpcVector(World, TEXT("WeatherCamVel"));
    TestTrue(TEXT("150 m/s move pushes WeatherCamVel > 120 m/s"), CamVel.A > 12000.f);

    Outdoors.Leave();
    TestFalse(TEXT("leaving Outdoors (hangar) deactivates precip even with override"), Precip.IsActive());
    TestNull(TEXT("leaving Outdoors destroys precip actor"), Precip.GetActor());
    TestNearlyEqual(TEXT("reported rain is 0 in hangar"), FSCSkyPrecip::GetReportedRainAmount(), 0.f, 1e-5f);
    FSCSkyPrecip::SetRainOverride({});

    // 6. Dry steady-state updates return early without loading MPC_SCWeather or rewriting parameters.
    {
        auto SetSentinel = [&](const FLinearColor& Value) {
            if (auto* Inst = Mpc ? World->GetParameterCollectionInstance(Mpc) : nullptr)
            {
                Inst->SetVectorParameterValue(TEXT("WeatherCamVel"), Value);
                Inst->SetVectorParameterValue(TEXT("WeatherSkyAmbient"), Value);
            }
        };
        const FLinearColor Sentinel(1.f, 2.f, 3.f, 4.f);
        FSCSkyPrecip Standalone;
        FSCSkyState DryState;
        DryState.bOn = true;
        DryState.Clouds.Weather = ESCSkyWeather::Clear;
        Standalone.Apply(*World, DryState);

        SetSentinel(Sentinel);
        Standalone.UpdateWeather(*World, DryState.Weather);
        TestTrue(TEXT("initial dry update does not touch WeatherCamVel"),
                 PrecipMpcVector(World, TEXT("WeatherCamVel")).Equals(Sentinel, 1e-5f));
        TestTrue(TEXT("initial dry update does not touch WeatherSkyAmbient"),
                 PrecipMpcVector(World, TEXT("WeatherSkyAmbient")).Equals(Sentinel, 1e-5f));

        FSCSkyWeatherState StormWeather;
        StormWeather.RainIntensity = 1.f;
        StormWeather.SkyAmbient = FLinearColor(12.f, 14.f, 16.f, 0.f);
        Standalone.UpdateWeather(*World, StormWeather);
        TestTrue(TEXT("standalone storm activates precip"), Standalone.IsActive());
        TestTrue(TEXT("particles leave the shelter-owned sky ambient alone"),
                 PrecipMpcVector(World, TEXT("WeatherSkyAmbient")).Equals(Sentinel, 1e-5f));

        // Transition Storm -> Dry clears actors and resets velocity once.
        Standalone.UpdateWeather(*World, DryState.Weather);
        TestFalse(TEXT("transition to dry deactivates precip"), Standalone.IsActive());
        TestTrue(TEXT("transition to dry zeroes WeatherCamVel"),
                 PrecipMpcVector(World, TEXT("WeatherCamVel")).Equals(FLinearColor(0.f, 0.f, 0.f, 0.f), 1e-5f));
        TestTrue(TEXT("destroying rain leaves light for drops still on glass"),
                 PrecipMpcVector(World, TEXT("WeatherSkyAmbient")).Equals(Sentinel, 1e-5f));

        // Subsequent dry updates return early and leave MPC untouched.
        SetSentinel(Sentinel);
        Standalone.UpdateWeather(*World, DryState.Weather);
        TestTrue(TEXT("subsequent dry update skips WeatherCamVel write"),
                 PrecipMpcVector(World, TEXT("WeatherCamVel")).Equals(Sentinel, 1e-5f));
        TestTrue(TEXT("subsequent dry update skips WeatherSkyAmbient write"),
                 PrecipMpcVector(World, TEXT("WeatherSkyAmbient")).Equals(Sentinel, 1e-5f));

        Standalone.Remove();
        FSCSkyShelter::ZeroParameters(World);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCWeatherSnowTest, "SCBridge.Weather.Snow",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCWeatherSnowTest::RunTest(const FString&)
{
    const auto Snow = FSCOutdoors::ParseWeather(TEXT("snow"));
    const auto Blizzard = FSCOutdoors::ParseWeather(TEXT("blizzard"));
    if (!TestTrue(TEXT("snow and blizzard parse"), Snow.IsSet() && Blizzard.IsSet())) return false;
    TestEqual(TEXT("snow follows the original four weather values"), uint8(*Snow), uint8(4));
    TestEqual(TEXT("blizzard follows snow"), uint8(*Blizzard), uint8(5));

    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath);
    if (!TestNotNull(TEXT("weather collection"), Mpc)) return false;
    FPrecipTestWorld Env;
    UWorld& World = *Env.World;
    auto* Inst = World.GetParameterCollectionInstance(Mpc);
    auto Amount = [&](const TCHAR* Name) {
        float Value = -1.f;
        Inst->GetScalarParameterValue(Name, Value);
        return Value;
    };
    auto Tick = [&](FSCOutdoors& Outdoors, double Time) {
        World.TimeSeconds = Time;
        Outdoors.UpdateView(FVector(100, 200, 180));
    };

    FSCOutdoors Outdoors;
    Outdoors.Enter(World, 0.0);
    Outdoors.SetWeather(ESCSkyWeather::Storm, false);
    Tick(Outdoors, 1.0);
    const auto& Precip = Outdoors.GetSky().GetPrecip();
    const int32 RainCount = Precip.GetDropCount();
    TestTrue(TEXT("storm has drops"), RainCount > 0);
    Outdoors.SetWeather(*Snow, false);
    Tick(Outdoors, 14.0);
    TestEqual(TEXT("snow uses the rain drop budget"), Precip.GetDropCount(), RainCount);
    TestEqual(TEXT("snow has no splashes"), Precip.GetSplashCount(), 0);
    TestEqual(TEXT("rain stops when snow starts"), Precip.GetEffectiveRainAmount(), 0.f);
    TestTrue(TEXT("falling snow uses the shelter capture"), Outdoors.GetSky().GetShelter().IsActive());
    TestEqual(TEXT("the common shelter gate rejects flakes below a roof"),
              FSCSkyShelter::EvaluateSurfaceOpenness(1.f, 0.f, true, true, 180.f, 1.f), 0.f);
    const float LightFall = Amount(TEXT("SnowIntensity"));
    TestTrue(TEXT("light snowfall populates the field without activating the blizzard veil"), LightFall >= 0.65f && LightFall < 0.95f);
    float Blend = 0.f, StreakLength = 0.f;
    FSCSkyPrecip::ComputeFlightStreak(150.f, 3.f, Blend, StreakLength, true);
    TestTrue(TEXT("at 150 m/s snow uses a short shutter-length streak"), Blend == 1.f && StreakLength >= 65.f && StreakLength <= 90.f);
    const float ThinCover = Amount(TEXT("SnowAmount"));
    TestTrue(TEXT("light snow accumulates thin cover"), ThinCover > 0.f && ThinCover < 0.5f);
    if (auto* Field = Precip.GetRainMeshComponent(); TestNotNull(TEXT("snow uses the rain field"), Field))
    {
        auto* Style = CastChecked<UMaterialInstanceDynamic>(Field->GetMaterial(0));
        TestEqual(TEXT("the field selects the flake shader"), Style->K2_GetScalarParameterValue(TEXT("SpriteShape")), 1.f);
        const float Speed = Style->K2_GetScalarParameterValue(TEXT("FallSpeed"));
        TestTrue(TEXT("snow falls at 1.5 to 2.5 m/s"), Speed >= 150.f && Speed <= 250.f);
    }

    Outdoors.SetWeather(*Blizzard, false);
    Tick(Outdoors, 34.0);
    TestTrue(TEXT("blizzard is denser and adds cover"),
             Amount(TEXT("SnowIntensity")) > LightFall && Amount(TEXT("SnowAmount")) > ThinCover);
    if (auto* Actor = Precip.GetActor(); TestNotNull(TEXT("the blizzard field is active"), Actor))
        TestEqual(TEXT("blizzard adds a fog volume to the field"), TInlineComponentArray<UStaticMeshComponent*>(Actor).Num(), 2);
    Outdoors.SetWeather(*Snow, false);
    if (auto* Actor = Precip.GetActor(); TestNotNull(TEXT("the light snow field is active"), Actor))
        TestEqual(TEXT("light snow releases the blizzard fog volume"), TInlineComponentArray<UStaticMeshComponent*>(Actor).Num(), 1);
    Outdoors.SetWeather(ESCSkyWeather::Storm, false);
    Tick(Outdoors, 35.0);
    TestEqual(TEXT("snow stops when rain returns"), Amount(TEXT("SnowIntensity")), 0.f);
    TestTrue(TEXT("rain returns with snow still on the ground"),
             Precip.GetEffectiveRainAmount() > 0.f && Amount(TEXT("SnowAmount")) > 0.f);
    Outdoors.SetWeather(ESCSkyWeather::Deck, false);
    const float BeforeMelt = Amount(TEXT("SnowAmount"));
    Tick(Outdoors, 55.0);
    TestTrue(TEXT("snow melts gradually"), Amount(TEXT("SnowAmount")) > 0.f && Amount(TEXT("SnowAmount")) < BeforeMelt);
    Tick(Outdoors, 300.0);
    TestEqual(TEXT("snow melts fully"), Amount(TEXT("SnowAmount")), 0.f);
    TestFalse(TEXT("dry weather releases the field"), Precip.IsActive());
    Inst->SetScalarParameterValue(TEXT("SnowAmount"), 0.13f);
    Tick(Outdoors, 301.0);
    TestEqual(TEXT("steady dry leaves weather parameters untouched"), Amount(TEXT("SnowAmount")), 0.13f);
    FSCSkyShelter::ZeroParameters(&World);

    Outdoors.SetWeather(*Blizzard, true);
    Tick(Outdoors, 400.0);
    TestFalse(TEXT("Low has no snow particles or shelter capture"),
              Precip.IsActive() || Outdoors.GetSky().GetShelter().IsActive());
    TestEqual(TEXT("Low leaves ground snow off"), Amount(TEXT("SnowAmount")), 0.f);
    auto* Exposure = Outdoors.GetGround()->FindComponentByClass<UPostProcessComponent>();
    if (TestNotNull(TEXT("Outdoors has a weather exposure volume"), Exposure))
    {
        TestFalse(TEXT("Low has no exposure for snow that it does not show"), Exposure->bEnabled);
        const auto Storm = [&](bool bLow) {
            Outdoors.SetWeather(ESCSkyWeather::Storm, bLow, {}, true);
            Tick(Outdoors, 400.0);
            return Exposure->bEnabled ? Exposure->Settings.AutoExposureBias : USCViewerSettings::Get()->ExposureBias;
        };
        const float Low = Storm(true);
        TestTrue(TEXT("a storm is dark at Low too"), Low < USCViewerSettings::Get()->ExposureBias - 1.f);
        TestEqual(TEXT("and as dark as at Default"), Low, Storm(false));
        Outdoors.SetWeather(*Blizzard, true);
        Tick(Outdoors, 400.0);
    }
    Outdoors.SetWeather(ESCSkyWeather::Clear, false);
    Tick(Outdoors, 400.0);
    TestEqual(TEXT("switching Low blizzard to Default clear exposes no hidden snow"), Amount(TEXT("SnowAmount")), 0.f);

    Outdoors.SetWeather(*Blizzard, false);
    Tick(Outdoors, 400.0);
    if (Exposure)
        TestFalse(TEXT("blizzard starts without jumping to full exposure"), Exposure->bEnabled);
    // What the picture gets, in stops: the volume's share of its bias.
    const auto Applied = [&] {
        return Exposure && Exposure->bEnabled
            ? Exposure->BlendWeight * (Exposure->Settings.AutoExposureBias - USCViewerSettings::Get()->ExposureBias) : 0.f;
    };
    double Now = 410.0;
    for (const ESCSkyWeather Next : {ESCSkyWeather::Clear, ESCSkyWeather::Broken, ESCSkyWeather::Storm})
    {
        Outdoors.SetWeather(*Blizzard, false, {}, true);
        TestEqual(TEXT("instant blizzard fills cover"), Amount(TEXT("SnowAmount")), 1.f);
        Outdoors.SetSun(55.f, 0.f);
        Tick(Outdoors, Now);
        const float Before = Applied();
        TestTrue(TEXT("full snow in daylight brightens"), Before > 1.5f);
        Outdoors.SetWeather(Next, false);
        Tick(Outdoors, Now += 0.05);
        TestNearlyEqual(TEXT("leaving blizzard does not jump"), Applied(), Before, 0.21f); // two stops a second for each share
        Tick(Outdoors, Now += 5.0);
        if (Next == ESCSkyWeather::Clear) TestTrue(TEXT("lying snow keeps its exposure under a clear sky"), Applied() > 0.9f);
        Now += 1.0;
    }
    Outdoors.SetWeather(ESCSkyWeather::Clear, false, {}, true);
    TestEqual(TEXT("instant clear removes cover"), Amount(TEXT("SnowAmount")), 0.f);

    Outdoors.SetWeather(*Snow, false);
    Outdoors.SetCaptureDriven(true);
    World.TimeSeconds += 8.53;
    Outdoors.UpdateView(FVector(100, 200, 180), true, 0.0);
    TestEqual(TEXT("render warm-up advances neither snow nor the weather clock"), Amount(TEXT("SnowAmount")), 0.f);
    const float WarmWeatherTime = Amount(TEXT("WeatherTime"));
    World.TimeSeconds += 8.53;
    Outdoors.UpdateView(FVector(100, 200, 180), true, 0.0);
    TestEqual(TEXT("a second warm-up sample keeps the weather clock frozen"), Amount(TEXT("WeatherTime")), WarmWeatherTime);
    Outdoors.UpdateView(FVector(100, 200, 180), true, 1.0);
    TestNearlyEqual(TEXT("one second of capture time adds one second of snow"), Amount(TEXT("SnowAmount")), 0.025f, 1e-4f);
    const float CapturedWeatherTime = Amount(TEXT("WeatherTime"));
    TestNearlyEqual(TEXT("weather shader animation uses the same capture second"), CapturedWeatherTime, WarmWeatherTime + 1.f, 1e-4f);
    World.TimeSeconds += 3.;
    Outdoors.UpdateView(FVector(100, 200, 180), true, 1.0);
    TestNearlyEqual(TEXT("a held frame adds no snow"), Amount(TEXT("SnowAmount")), 0.025f, 1e-4f);
    Outdoors.SetCaptureDriven(false);
    Tick(Outdoors, World.TimeSeconds + 1.0);
    TestNearlyEqual(TEXT("resuming live weather adds only the new world second"), Amount(TEXT("SnowAmount")), 0.05f, 1e-4f);
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
