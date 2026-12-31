// WP-W9 J2: planet host lifecycle, /planet/* route refusals, and load/unload twice leak check.
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Planet/UCPlanetHost.h"
#include "Planet/UCPlanetRpc.h"

namespace
{
constexpr EAutomationTestFlags HostTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

struct FPlanetTestWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("UCPlanetHostTest"));
    FPlanetTestWorld()
    {
        if (GEngine) GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    }
    ~FPlanetTestWorld()
    {
        if (GEngine) GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetHostLifecycleTest, "UnrealCitizen.Planet.HostLifecycle", HostTestFlags)
bool FUCPlanetHostLifecycleTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    AWorldSettings* Settings = World->GetWorldSettings();
    const bool bOrigBounds = Settings ? Settings->bEnableWorldBoundsChecks : true;
    const bool bOrigRebase = Settings ? Settings->bEnableWorldOriginRebasing : true;

    // 1. Nothing runs when no planet is loaded, and routes refuse when uc.Planet.Enable is 0.
    IConsoleVariable* EnableVar = IConsoleManager::Get().FindConsoleVariable(TEXT("uc.Planet.Enable"));
    if (!TestNotNull(TEXT("uc.Planet.Enable exists"), EnableVar)) return false;
    const int32 SavedEnable = EnableVar->GetInt();
    struct FRestoreEnable { IConsoleVariable* Var; int32 Val; ~FRestoreEnable() { if (Var) Var->Set(Val); } } Restore{EnableVar, SavedEnable};

    EnableVar->Set(0);
    {
        const TSharedRef<FJsonObject> Refused = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestFalse(TEXT("disabled route refuses"), Refused->GetBoolField(TEXT("ok")));
        TestTrue(TEXT("refusal carries one-line error"), !Refused->GetStringField(TEXT("error")).IsEmpty());
    }
    TestNull(TEXT("no planet host spawned while disabled"), AUCPlanetHost::Find(World));
    TestEqual(TEXT("0 open handles initially"), AUCPlanetHost::OpenHandleCount(), 0);

    EnableVar->Set(1);

    // 2. Unloaded status and error refusals.
    {
        const TSharedRef<FJsonObject> Empty = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestTrue(TEXT("unloaded status ok"), Empty->GetBoolField(TEXT("ok")));
        TestFalse(TEXT("not loaded"), Empty->GetBoolField(TEXT("loaded")));
        TestEqual(TEXT("0 tiles drawn"), int32(Empty->GetNumberField(TEXT("tiles_drawn"))), 0);
        TestEqual(TEXT("0 handles"), int32(Empty->GetNumberField(TEXT("handles"))), 0);

        const TSharedRef<FJsonObject> PoseUnloaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakeShared<FJsonObject>());
        TestFalse(TEXT("pose refuses when unloaded"), PoseUnloaded->GetBoolField(TEXT("ok")));

        TSharedRef<FJsonObject> BadLoad = MakeShared<FJsonObject>();
        BadLoad->SetStringField(TEXT("pieces"), TEXT("out/planet/does-not-exist-j2"));
        const TSharedRef<FJsonObject> BadRes = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), BadLoad);
        TestFalse(TEXT("missing pieces folder refused"), BadRes->GetBoolField(TEXT("ok")));
        TestEqual(TEXT("refused load leaks 0 handles"), AUCPlanetHost::OpenHandleCount(), 0);
    }

    // 3. Load and unload TWICE with the corpus body: settle tiles on pass 1, exercise pose + sun + airless,
    //    unload and assert zero tiles and zero handles left after each cycle.
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        TSharedRef<FJsonObject> LoadBody = MakeShared<FJsonObject>();
        LoadBody->SetBoolField(TEXT("corpus"), true);
        LoadBody->SetNumberField(TEXT("radius_m"), 10000);
        LoadBody->SetStringField(TEXT("seed"), TEXT("0x7C3A91E500000001"));
        LoadBody->SetNumberField(TEXT("relief"), 1.0);
        LoadBody->SetNumberField(TEXT("threads"), 4);
        LoadBody->SetStringField(TEXT("cache"), TEXT("none"));
        LoadBody->SetBoolField(TEXT("airless"), Pass == 1);

        const TSharedRef<FJsonObject> Loaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), LoadBody);
        if (!TestTrue(FString::Printf(TEXT("pass %d: /planet/load ok"), Pass), Loaded->GetBoolField(TEXT("ok"))))
            return false;
        TestEqual(FString::Printf(TEXT("pass %d: 1 open handle"), Pass), AUCPlanetHost::OpenHandleCount(), 1);

        // Second load while already loaded must refuse cleanly.
        const TSharedRef<FJsonObject> DoubleLoad = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), LoadBody);
        TestFalse(FString::Printf(TEXT("pass %d: double load refused"), Pass), DoubleLoad->GetBoolField(TEXT("ok")));

        AUCPlanetHost* Host = AUCPlanetHost::Find(World);
        if (!TestNotNull(TEXT("host actor exists"), Host)) return false;
        if (Settings) TestFalse(TEXT("world bounds check off while loaded"), Settings->bEnableWorldBoundsChecks);

        // Pump the host until baked and settled in orbit (10 km altitude -> ~20 tiles, builds in well under a second after bake).
        const double Deadline = FPlatformTime::Seconds() + 60.0;
        while (!Host->IsSettled() && !Host->HasBakeFailed() && FPlatformTime::Seconds() < Deadline)
        {
            Host->StepHost(0.016f);
            FPlatformProcess::Sleep(0.005f);
        }
        if (!TestTrue(FString::Printf(TEXT("pass %d: settled in orbit"), Pass), Host->IsSettled())) return false;

        // Move pose via /planet/pose and adjust sun via /planet/sun, then settle again.
        TSharedRef<FJsonObject> PoseBody = MakeShared<FJsonObject>();
        PoseBody->SetNumberField(TEXT("latitude"), 10.0);
        PoseBody->SetNumberField(TEXT("longitude"), 20.0);
        PoseBody->SetNumberField(TEXT("height"), 15000.0);
        PoseBody->SetNumberField(TEXT("heading"), 45.0);
        PoseBody->SetNumberField(TEXT("pitch"), -60.0);
        PoseBody->SetNumberField(TEXT("roll"), 0.0);
        const TSharedRef<FJsonObject> Posed = UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), PoseBody);
        TestTrue(FString::Printf(TEXT("pass %d: /planet/pose ok"), Pass), Posed->GetBoolField(TEXT("ok")));
        TestFalse(FString::Printf(TEXT("pass %d: not settled until selection runs for new pose"), Pass), Host->IsSettled());
        TestTrue(FString::Printf(TEXT("pass %d: busy right after /planet/pose"), Pass), Host->IsBusy());

        TSharedRef<FJsonObject> SunBody = MakeShared<FJsonObject>();
        SunBody->SetNumberField(TEXT("elevation_deg"), 12.0);
        SunBody->SetNumberField(TEXT("azimuth_deg"), 110.0);
        const TSharedRef<FJsonObject> SunRes = UCPlanetRpc::Dispatch(World, TEXT("/planet/sun"), SunBody);
        TestTrue(FString::Printf(TEXT("pass %d: /planet/sun ok"), Pass), SunRes->GetBoolField(TEXT("ok")));

        while (!Host->IsSettled() && !Host->HasBakeFailed() && FPlatformTime::Seconds() < Deadline)
        {
            Host->StepHost(0.016f);
            FPlatformProcess::Sleep(0.005f);
        }
        const TSharedRef<FJsonObject> Status = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestTrue(FString::Printf(TEXT("pass %d: settled after pose"), Pass), Status->GetBoolField(TEXT("settled")));
        TestTrue(FString::Printf(TEXT("pass %d: tiles drawn > 0"), Pass), Status->GetNumberField(TEXT("tiles_drawn")) > 0);
        TestEqual(FString::Printf(TEXT("pass %d: drawn == wanted"), Pass),
                  int32(Status->GetNumberField(TEXT("tiles_drawn"))), int32(Status->GetNumberField(TEXT("tiles_wanted"))));
        TestEqual(FString::Printf(TEXT("pass %d: waiting == 0"), Pass), int32(Status->GetNumberField(TEXT("tiles_waiting"))), 0);

        // Unload and verify zero tiles, zero components, zero handles, and restored world settings.
        const TSharedRef<FJsonObject> Unloaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
        TestTrue(FString::Printf(TEXT("pass %d: /planet/unload ok"), Pass), Unloaded->GetBoolField(TEXT("ok")));
        TestFalse(FString::Printf(TEXT("pass %d: unloaded status loaded=false"), Pass), Unloaded->GetBoolField(TEXT("loaded")));

        const TSharedRef<FJsonObject> After = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestFalse(FString::Printf(TEXT("pass %d: after unload loaded=false"), Pass), After->GetBoolField(TEXT("loaded")));
        TestEqual(FString::Printf(TEXT("pass %d: 0 tiles wanted after unload"), Pass), int32(After->GetNumberField(TEXT("tiles_wanted"))), 0);
        TestEqual(FString::Printf(TEXT("pass %d: 0 tiles drawn after unload"), Pass), int32(After->GetNumberField(TEXT("tiles_drawn"))), 0);
        TestEqual(FString::Printf(TEXT("pass %d: 0 tiles built after unload"), Pass), int32(After->GetNumberField(TEXT("tiles_built"))), 0);
        TestEqual(FString::Printf(TEXT("pass %d: 0 tiles waiting after unload"), Pass), int32(After->GetNumberField(TEXT("tiles_waiting"))), 0);
        TestEqual(FString::Printf(TEXT("pass %d: 0 open handles after unload"), Pass), int32(After->GetNumberField(TEXT("handles"))), 0);
        TestNull(FString::Printf(TEXT("pass %d: host actor destroyed"), Pass), AUCPlanetHost::Find(World));
        if (Settings)
        {
            TestEqual(TEXT("world bounds check restored"), Settings->bEnableWorldBoundsChecks, bOrigBounds);
            TestEqual(TEXT("world origin rebasing restored"), Settings->bEnableWorldOriginRebasing, bOrigRebase);
        }
    }
    return !HasAnyErrors();
}
#endif
