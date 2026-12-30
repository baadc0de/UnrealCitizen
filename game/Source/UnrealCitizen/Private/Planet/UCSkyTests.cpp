// The sky's clock on the game's side (docs/07-sky-and-weather.md section 5): the start label and the sun over the valley.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/UCSky.h"
#include "Sim/UCSimTestAccess.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSkyLabelTest, "UnrealCitizen.Sim.Sky.StartLabel",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FUCSkyLabelTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("the library has the sky's clock"), UCSim::HasSky())) return false;
    UcApi Older = *UCSim::Api();
    Older.capabilities &= ~uint64(UC_CAP_SKY);
    TestFalse(TEXT("not without its bit"), UCSim::HasSky(Older));
    TestEqual(TEXT("such a library still opens sessions"), UCSim::CheckApi(UC_OK, Older), uint32(UC_OK));

    const FDateTime At(1970, 1, 1, 0, 0, 10);
    TestEqual(TEXT("the wall clock, 60 ticks a second"), UCSim::StartLabel(TEXT("UnrealCitizen -game"), At), uint64(600));
    TestEqual(TEXT("the switch"), UCSim::StartLabel(TEXT("UnrealCitizen -UCStartTick=107000000000"), At), uint64(107000000000));
    TestEqual(TEXT("the switch at 0"), UCSim::StartLabel(TEXT("UnrealCitizen -UCStartTick=0"), At), uint64(0));

    for (const uint64 Label : {uint64(0), uint64(107000000000)})
    {
        uint32 Code = 0;
        TUniquePtr<FUCSimSession> S = FUCSimSession::Create(UCSim::ToyConfig(UC_OFFLINE), Code, Label);
        if (!TestNotNull(TEXT("a session"), S.Get())) return false;
        UcStatus St = UCSim::Record<UcStatus>();
        S->Step(2);
        S->Status(St);
        TestEqual(TEXT("two ticks after its label"), St.tick, Label + 2);
    }

    // An older library opens the game's session at 0; a label that was asked for is refused, not dropped.
    FUCSimTestAccess::HideSky(true);
    ON_SCOPE_EXIT { FUCSimTestAccess::HideSky(false); };
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> S = FUCSimSession::Create(UCSim::ToyConfig(UC_OFFLINE), Code, UCSim::StartLabel(TEXT("UnrealCitizen -game"), At));
    if (!TestNotNull(TEXT("a session of an older library"), S.Get())) return false;
    UcStatus St = UCSim::Record<UcStatus>();
    S->Status(St);
    TestEqual(TEXT("at tick 0"), St.tick, uint64(0));
    S = FUCSimSession::Create(UCSim::ToyConfig(UC_OFFLINE), Code, UCSim::StartLabel(TEXT("UnrealCitizen -UCStartTick=600"), At));
    TestNull(TEXT("none at a label that was asked for"), S.Get());
    TestEqual(TEXT("refused by name"), Code, uint32(UC_UNSUPPORTED));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSkyValleyTest, "UnrealCitizen.Sim.Sky.Valley",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FUCSkyValleyTest::RunTest(const FString&)
{
    const FUCSkyPlace& Valley = UCSky::ValleyStandIn();
    UcLocalSun Clock;
    if (!TestTrue(TEXT("a clock"), UCSky::Clock(Valley, 0, Clock))) return false;
    TestEqual(TEXT("tick 0 is noon"), Clock.hour_ms, uint32(43'200'000));
    TestEqual(TEXT("the sun rises there"), Clock.day, uint32(UC_SUN_RISES));

    // Bearings from north, turned into the level's yaw by its heading.
    auto Expect = [&](const TCHAR* What, uint64 Tick, double Bearing, double Height) {
        FVector Sun;
        TestTrue(What, UCSky::ToSun(Valley, Tick, Sun));
        const FVector Want = FRotator(Height, Bearing - Valley.HeadingDeg, 0).Vector();
        const double Off = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Sun | Want, -1.0, 1.0)));
        TestTrue(FString::Printf(TEXT("%s: the sun at %s, %.4f degrees from %s"), What, *Sun.ToString(), Off, *Want.ToString()), Off < 0.01);
    };
    Expect(TEXT("noon in the south"), 0, 180, 55);
    Expect(TEXT("sunset in the west"), Clock.sunset_tick, 270, 0);
    Expect(TEXT("sunrise in the east"), Clock.sunrise_tick, 90, 0);
    // The sun of the prepared level is a light turned by (-45, -30, 0): this one stands there at 09:59.
    constexpr uint64 Morning = 1'384'655;
    UCSky::Clock(Valley, Morning, Clock);
    TestEqual(TEXT("09:58"), Clock.hour_ms / 60'000, uint32(9 * 60 + 58));
    Expect(TEXT("the prepared level's sun"), Morning, Valley.HeadingDeg + 150, 45);
    return true;
}
#endif
