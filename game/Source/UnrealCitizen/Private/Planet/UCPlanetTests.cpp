// WP-W9 section 5.2 on the game's side: the library says it has a planet (UC_CAP_PLANET, the older one says so in
// one log line), the corpus body bakes behind the open, and one tile comes back through the wrapper.
#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Planet/UCPlanet.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetTileTest, "UnrealCitizen.Sim.Planet.Tile",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FUCPlanetTileTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("the library has a planet"), UCSim::HasPlanet())) return false;
    UcApi Older = *UCSim::Api();
    Older.capabilities &= ~uint64(UC_CAP_PLANET);
    TestFalse(TEXT("not without its bit"), UCSim::HasPlanet(Older));
    TestEqual(TEXT("such a library still opens sessions"), UCSim::CheckApi(UC_OK, Older), uint32(UC_OK));

    // The corpus body: the sample pieces, no folder. UcPlanetBody is a plain row (no record prefix): zero it whole.
    UcPlanetConfig Config = UCSim::Record<UcPlanetConfig>();
    UcPlanetBody Body{};
    Body.id = 0;
    Body.radius_m = 10'000;
    Body.sea_mm = 0;
    Body.relief_q16 = 65'536;
    Config.seed = uint64(0x7C3A91E500000001); // uc-planet's corpus seed
    Config.bodies = &Body;
    Config.body_count = 1;
    Config.threads = 4;
    Config.corpus = 1;
    uint32 Code = 0;
    TUniquePtr<FUCPlanet> Planet = FUCPlanet::Open(Config, Code);
    if (!TestNotNull(TEXT("a planet"), Planet.Get())) return false;

    // The bake runs on the library's own thread: poll to ready (a minute is many times the corpus bake).
    UcPlanetStatus St = UCSim::Record<UcPlanetStatus>();
    const double Until = FPlatformTime::Seconds() + 60.0;
    do
    {
        Code = Planet->Status(St);
        if (Code != UC_OK) break;
        FPlatformProcess::YieldThread();
    } while (St.phase != UC_PLANET_PHASE_READY && FPlatformTime::Seconds() < Until);
    TestEqual(TEXT("the status answers"), Code, uint32(UC_OK));
    TestEqual(TEXT("ready"), St.phase, uint32(UC_PLANET_PHASE_READY));
    TestTrue(TEXT("all steps done"), St.total > 1 && St.done == St.total);
    TestEqual(TEXT("nothing failed"), St.result, uint32(UC_OK));

    // The body's numbers: the corpus body's lattice level.
    UcPlanetBodyInfo Info = UCSim::Record<UcPlanetBodyInfo>();
    TestEqual(TEXT("body 0"), Planet->Body(0, Info), uint32(UC_OK));
    TestEqual(TEXT("the corpus body's k"), Info.k, uint32(14));
    TestEqual(TEXT("tile levels"), Info.levels, uint32(9));

    // One tile, with its bound around a height under a direction.
    UcPlanetTile Tile = UCSim::Record<UcPlanetTile>();
    TArray<UcPlanetPost> Posts;
    TestEqual(TEXT("a tile"), Planet->Tile(0, 0, 0, 0, 0, Tile, Posts), uint32(UC_OK));
    TestEqual(TEXT("the posts"), uint32(Posts.Num()), uint32(UC_PLANET_TILE_POSTS));
    TestTrue(TEXT("a skirt"), Tile.skirt_mm > 0);
    TestTrue(TEXT("heights that differ"), Tile.height_range_mm[1] > Tile.height_range_mm[0]);
    const UcPlanetPost& Post = Posts[33 * UC_PLANET_TILE_SIDE + 33]; // the middle post
    TestEqual(TEXT("the layers sum to 255"), uint32(Post.record[0] + Post.record[1] + Post.record[2] + Post.record[3]), uint32(255));
    int32 BoundMm[2] = {0, 0};
    TestEqual(TEXT("a bound"), Planet->Bound(0, 0, 0, 0, 0, BoundMm), uint32(UC_OK));
    const double Dir[3] = {1.0, 0.0, 0.0}; // face 0 looks along +X
    int32 HeightMm = 0;
    TestEqual(TEXT("a height"), Planet->Height(0, Dir, HeightMm), uint32(UC_OK));
    TestTrue(TEXT("the height inside the face's bound"), HeightMm >= BoundMm[0] && HeightMm <= BoundMm[1]);

    // Wrong input is an answer, not a crash: a body out of range, a face, a null direction.
    TestEqual(TEXT("a body out of range"), Planet->Body(1, Info), uint32(UC_INVALID));
    TestEqual(TEXT("a face"), Planet->Tile(0, 6, 0, 0, 0, Tile, Posts), uint32(UC_INVALID));
    double NotUnit[3] = {2.0, 0.0, 0.0};
    TestEqual(TEXT("not a unit vector"), Planet->Height(0, NotUnit, HeightMm), uint32(UC_INVALID));

    // The library knows a closed handle: a second close and a call after it are answers.
    TestEqual(TEXT("close"), Planet->Close(), uint32(UC_OK));
    TestEqual(TEXT("a second close"), Planet->Close(), uint32(UC_INVALID));
    TestEqual(TEXT("a status after the close"), Planet->Status(St), uint32(UC_INVALID));
    return true;
}
#endif
