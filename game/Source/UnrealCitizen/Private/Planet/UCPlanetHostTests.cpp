// WP-W9 J2 (rounds 1 & 2): planet host lifecycle, ground material & orbit-map identity guard, pose-wait identity,
// failed-tile back-off & give-up, and obsolete completed tile discard before InstallPlain.
#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/Texture2DArray.h"
#include "Engine/TexturePlatformData.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/UCPlanetGround.h"
#include "Planet/UCPlanetHost.h"
#include "Planet/UCPlanetRpc.h"
#include "SCTerrainTile.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCPlanetHostTest, Log, All);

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

struct FEnablePlanetGuard
{
    IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("uc.Planet.Enable"));
    int32 Saved = 0;
    explicit FEnablePlanetGuard(int32 NewVal = 1)
    {
        if (Var)
        {
            Saved = Var->GetInt();
            Var->Set(NewVal);
        }
    }
    ~FEnablePlanetGuard()
    {
        if (Var) Var->Set(Saved);
    }
};

TSharedRef<FJsonObject> MakeCorpusLoadJson(bool bAirless = false)
{
    TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetBoolField(TEXT("corpus"), true);
    Body->SetNumberField(TEXT("radius_m"), 10000);
    Body->SetStringField(TEXT("seed"), TEXT("0x7C3A91E500000001"));
    Body->SetNumberField(TEXT("relief"), 1.0);
    Body->SetNumberField(TEXT("threads"), 4);
    Body->SetStringField(TEXT("cache"), TEXT("none"));
    Body->SetBoolField(TEXT("airless"), bAirless);
    return Body;
}

TSharedRef<FJsonObject> MakePoseJson(double Lat, double Lon, double HeightM, double Heading = 0.0, double Pitch = -45.0)
{
    TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetNumberField(TEXT("latitude"), Lat);
    Body->SetNumberField(TEXT("longitude"), Lon);
    Body->SetNumberField(TEXT("height"), HeightM);
    Body->SetNumberField(TEXT("heading"), Heading);
    Body->SetNumberField(TEXT("pitch"), Pitch);
    Body->SetNumberField(TEXT("roll"), 0.0);
    return Body;
}

bool PumpUntil(AUCPlanetHost* Host, TFunctionRef<bool()> Cond, double TimeoutS = 60.0)
{
    const double Deadline = FPlatformTime::Seconds() + TimeoutS;
    while (!Cond() && !Host->HasBakeFailed() && FPlatformTime::Seconds() < Deadline)
    {
        Host->StepHost(0.016f);
        FPlatformProcess::Sleep(0.002f);
    }
    return Cond();
}

/** Tiny bit writer for constructing known BC7 test blocks (pixel 0 verification). */
struct FTestBitWriter
{
    uint64 Lo = 0;
    uint64 Hi = 0;
    int32 Pos = 0;
    void Write(uint32 Val, int32 Bits)
    {
        const uint64 Masked = uint64(Val) & ((1ULL << Bits) - 1ULL);
        if (Pos < 64)
        {
            Lo |= Masked << Pos;
            if (Pos + Bits > 64) Hi |= Masked >> (64 - Pos);
        }
        else
        {
            Hi |= Masked << (Pos - 64);
        }
        Pos += Bits;
    }
    void ToBlock(uint8 (&Out)[16]) const
    {
        FMemory::Memcpy(Out, &Lo, 8);
        FMemory::Memcpy(Out + 8, &Hi, 8);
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
    FEnablePlanetGuard Guard(0);
    if (!TestNotNull(TEXT("uc.Planet.Enable exists"), Guard.Var)) return false;

    {
        const TSharedRef<FJsonObject> Refused = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestFalse(TEXT("disabled route refuses"), Refused->GetBoolField(TEXT("ok")));
        TestTrue(TEXT("refusal carries one-line error"), !Refused->GetStringField(TEXT("error")).IsEmpty());
    }
    TestNull(TEXT("no planet host spawned while disabled"), AUCPlanetHost::Find(World));
    TestEqual(TEXT("0 open handles initially"), AUCPlanetHost::OpenHandleCount(), 0);

    Guard.Var->Set(1);

    // 2. Unloaded status and error refusals.
    {
        const TSharedRef<FJsonObject> Empty = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestTrue(TEXT("unloaded status ok"), Empty->GetBoolField(TEXT("ok")));
        TestFalse(TEXT("not loaded"), Empty->GetBoolField(TEXT("loaded")));
        TestEqual(TEXT("0 tiles drawn"), int32(Empty->GetNumberField(TEXT("tiles_drawn"))), 0);
        TestEqual(TEXT("0 tiles failed"), int32(Empty->GetNumberField(TEXT("tiles_failed"))), 0);
        TestEqual(TEXT("0 handles"), int32(Empty->GetNumberField(TEXT("handles"))), 0);
        TestEqual(TEXT("unloaded ground_material is none"), Empty->GetStringField(TEXT("ground_material")), FString(TEXT("none")));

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
        const TSharedRef<FJsonObject> LoadBody = MakeCorpusLoadJson(Pass == 1);
        const TSharedRef<FJsonObject> Loaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), LoadBody);
        if (!TestTrue(FString::Printf(TEXT("pass %d: /planet/load ok"), Pass), Loaded->GetBoolField(TEXT("ok"))))
            return false;
        TestEqual(FString::Printf(TEXT("pass %d: 1 open handle"), Pass), AUCPlanetHost::OpenHandleCount(), 1);

        const TSharedRef<FJsonObject> DoubleLoad = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), LoadBody);
        TestFalse(FString::Printf(TEXT("pass %d: double load refused"), Pass), DoubleLoad->GetBoolField(TEXT("ok")));

        AUCPlanetHost* Host = AUCPlanetHost::Find(World);
        if (!TestNotNull(TEXT("host actor exists"), Host)) return false;
        if (Settings) TestFalse(TEXT("world bounds check off while loaded"), Settings->bEnableWorldBoundsChecks);

        if (!TestTrue(FString::Printf(TEXT("pass %d: settled in orbit"), Pass), PumpUntil(Host, [Host] { return Host->IsSettled(); })))
            return false;

        const TSharedRef<FJsonObject> Posed = UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(10.0, 20.0, 15000.0, 45.0, -60.0));
        TestTrue(FString::Printf(TEXT("pass %d: /planet/pose ok"), Pass), Posed->GetBoolField(TEXT("ok")));
        TestFalse(FString::Printf(TEXT("pass %d: not settled until selection runs for new pose"), Pass), Host->IsSettled());
        TestTrue(FString::Printf(TEXT("pass %d: busy right after /planet/pose"), Pass), Host->IsBusy());

        TSharedRef<FJsonObject> SunBody = MakeShared<FJsonObject>();
        SunBody->SetNumberField(TEXT("elevation_deg"), 12.0);
        SunBody->SetNumberField(TEXT("azimuth_deg"), 110.0);
        const TSharedRef<FJsonObject> SunRes = UCPlanetRpc::Dispatch(World, TEXT("/planet/sun"), SunBody);
        TestTrue(FString::Printf(TEXT("pass %d: /planet/sun ok"), Pass), SunRes->GetBoolField(TEXT("ok")));

        PumpUntil(Host, [Host] { return Host->IsSettled(); });
        const TSharedRef<FJsonObject> Status = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestTrue(FString::Printf(TEXT("pass %d: settled after pose"), Pass), Status->GetBoolField(TEXT("settled")));
        TestTrue(FString::Printf(TEXT("pass %d: tiles drawn > 0"), Pass), Status->GetNumberField(TEXT("tiles_drawn")) > 0);
        TestEqual(FString::Printf(TEXT("pass %d: drawn == wanted"), Pass),
                  int32(Status->GetNumberField(TEXT("tiles_drawn"))), int32(Status->GetNumberField(TEXT("tiles_wanted"))));
        TestEqual(FString::Printf(TEXT("pass %d: waiting == 0"), Pass), int32(Status->GetNumberField(TEXT("tiles_waiting"))), 0);
        TestEqual(FString::Printf(TEXT("pass %d: failed == 0"), Pass), int32(Status->GetNumberField(TEXT("tiles_failed"))), 0);

        const TSharedRef<FJsonObject> Unloaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
        TestTrue(FString::Printf(TEXT("pass %d: /planet/unload ok"), Pass), Unloaded->GetBoolField(TEXT("ok")));
        TestFalse(FString::Printf(TEXT("pass %d: unloaded status loaded=false"), Pass), Unloaded->GetBoolField(TEXT("loaded")));

        const TSharedRef<FJsonObject> After = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestFalse(FString::Printf(TEXT("pass %d: after unload loaded=false"), Pass), After->GetBoolField(TEXT("loaded")));
        TestEqual(FString::Printf(TEXT("pass %d: 0 tiles drawn after unload"), Pass), int32(After->GetNumberField(TEXT("tiles_drawn"))), 0);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetGroundMaterialTest, "UnrealCitizen.Planet.GroundMaterial", HostTestFlags)
bool FUCPlanetGroundMaterialTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    // 1. Verify BC7 pixel-(0,0) decoder on known Mode 6, Mode 5 (rotated), and reserved 0x00 blocks.
    {
        uint8 ZeroBlock[16] = {};
        FColor Out;
        TestFalse(TEXT("BC7 reserved mode 0x00 rejected"), UCPlanetGround::DecodeBC7Pixel0(ZeroBlock, Out));

        // Mode 6: (R,G,B,A) = (200, 100, 50, 254), P0=0, P1=1, anchor index = 0.
        FTestBitWriter W6;
        W6.Write(0x40u, 7);          // mode 6 (6 zeros + 1)
        W6.Write(100u, 7); W6.Write(100u, 7); // R0, R1
        W6.Write(50u, 7);  W6.Write(50u, 7);  // G0, G1
        W6.Write(25u, 7);  W6.Write(25u, 7);  // B0, B1
        W6.Write(127u, 7); W6.Write(127u, 7); // A0, A1
        W6.Write(0u, 1);   W6.Write(1u, 1);   // P0, P1
        W6.Write(0u, 3);                      // pixel 0 anchor index (4-1 = 3 bits)
        uint8 B6[16]; W6.ToBlock(B6);
        TestTrue(TEXT("BC7 mode 6 decoded"), UCPlanetGround::DecodeBC7Pixel0(B6, Out));
        TestEqual(TEXT("BC7 mode 6 R"), Out.R, uint8(200));
        TestEqual(TEXT("BC7 mode 6 G"), Out.G, uint8(100));
        TestEqual(TEXT("BC7 mode 6 B"), Out.B, uint8(50));
        TestEqual(TEXT("BC7 mode 6 A"), Out.A, uint8(254));

        // Mode 5 with rotation=2 (swaps G and A): unrotated (R=170, G=255, B=85, A=128) -> output (170, 128, 85, 255).
        FTestBitWriter W5;
        W5.Write(0x20u, 6);          // mode 5
        W5.Write(2u, 2);             // rotation 2: swap G and A
        W5.Write(85u, 7);  W5.Write(85u, 7);  // R -> (85<<1)|(85>>6) = 171
        W5.Write(127u, 7); W5.Write(127u, 7); // G -> 255
        W5.Write(42u, 7);  W5.Write(42u, 7);  // B -> 84
        W5.Write(128u, 8); W5.Write(128u, 8); // A -> 128
        W5.Write(0u, 1);                      // color anchor index (2-1 = 1 bit)
        W5.Write(0u, 30);                     // remaining 15 * 2 color index bits
        W5.Write(0u, 1);                      // alpha anchor index (2-1 = 1 bit)
        uint8 B5[16]; W5.ToBlock(B5);
        TestTrue(TEXT("BC7 mode 5 decoded"), UCPlanetGround::DecodeBC7Pixel0(B5, Out));
        TestEqual(TEXT("BC7 mode 5 R"), Out.R, uint8(171));
        TestEqual(TEXT("BC7 mode 5 G (swapped with A)"), Out.G, uint8(128));
        TestEqual(TEXT("BC7 mode 5 B"), Out.B, uint8(84));
        TestEqual(TEXT("BC7 mode 5 A (swapped with G)"), Out.A, uint8(255));
    }

    // 2. Verify OrbitNormalTextureMatchesBody accepts a matching body's orbit maps and rejects another body's.
    {
        UcPlanetConfig Cfg = UCSim::Record<UcPlanetConfig>();
        UcPlanetBody Spec{};
        Spec.id = 0; Spec.radius_m = 10000; Spec.sea_mm = 0; Spec.relief_q16 = 65536;
        Cfg.seed = uint64(0x7C3A91E500000001ULL);
        Cfg.bodies = &Spec; Cfg.body_count = 1; Cfg.threads = 4; Cfg.corpus = 1;
        uint32 Code = 0;
        TUniquePtr<FUCPlanet> Planet = FUCPlanet::Open(Cfg, Code);
        if (!TestNotNull(TEXT("corpus planet opened"), Planet.Get())) return false;
        UcPlanetStatus St = UCSim::Record<UcPlanetStatus>();
        const double Deadline = FPlatformTime::Seconds() + 60.0;
        while (Planet->Status(St) == UC_OK && St.phase != UC_PLANET_PHASE_READY && FPlatformTime::Seconds() < Deadline)
            FPlatformProcess::Sleep(0.002f);
        UcPlanetBodyInfo Info = UCSim::Record<UcPlanetBodyInfo>();
        if (!TestEqual(TEXT("corpus body info"), Planet->Body(0, Info), uint32(UC_OK))) return false;

        const uint32 Level = FMath::Min<uint32>(10u, Info.k - 6u);
        const int32 Side = 1 << Level;
        UTexture2DArray* MatchTex = UTexture2DArray::CreateTransient(Side, Side, 6, PF_B8G8R8A8);
        UTexture2DArray* WrongTex = UTexture2DArray::CreateTransient(Side, Side, 6, PF_B8G8R8A8);
        if (!TestNotNull(TEXT("transient textures created"), MatchTex) || !TestNotNull(TEXT("wrong tex"), WrongTex)) return false;

        auto FillNormals = [&](UTexture2DArray* Tex, bool bInvertTangents) {
            FTexture2DMipMap& Mip = Tex->GetPlatformData()->Mips[0];
            uint8* Dst = static_cast<uint8*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
            TArray<UcPlanetTexel> Texels;
            for (uint32 Face = 0; Face < 6; ++Face)
            {
                Planet->Map(0, Face, Level, Texels);
                uint8* Slice = Dst + int64(Face) * Side * Side * 4;
                for (int32 Y = 0; Y < Side; ++Y)
                {
                    for (int32 X = 0; X < Side; ++X)
                    {
                        const UcPlanetTexel& T = Texels[Y * Side + X];
                        int32 Nx = T.normal_q15[0], Ny = T.normal_q15[1], Nz = T.normal_q15[2];
                        if (bInvertTangents)
                        {
                            // Rotate face normals by swapping X/Y/Z components across faces -> simulates a foreign body.
                            const int32 Tmp = Nx; Nx = -Ny; Ny = Nz; Nz = Tmp;
                        }
                        const uint8 R = uint8(FMath::Clamp(FMath::RoundToInt32((double(Nx) / 32767.0 + 1.0) * 127.5), 0, 255));
                        const uint8 G = uint8(FMath::Clamp(FMath::RoundToInt32((double(Ny) / 32767.0 + 1.0) * 127.5), 0, 255));
                        const uint8 B = uint8(FMath::Clamp(FMath::RoundToInt32((double(Nz) / 32767.0 + 1.0) * 127.5), 0, 255));
                        uint8* Px = Slice + (int64(Y) * Side + X) * 4;
                        Px[0] = B; Px[1] = G; Px[2] = R; Px[3] = 255; // PF_B8G8R8A8
                    }
                }
            }
            Mip.BulkData.Unlock();
        };
        FillNormals(MatchTex, false);
        FillNormals(WrongTex, true);

        FString Detail;
        TestTrue(TEXT("matching orbit normals accepted: ") + Detail,
                 UCPlanetGround::OrbitNormalTextureMatchesBody(*MatchTex, *Planet, 0, Info.k, Detail));
        TestFalse(TEXT("foreign-body orbit normals rejected: ") + Detail,
                  UCPlanetGround::OrbitNormalTextureMatchesBody(*WrongTex, *Planet, 0, Info.k, Detail));
        Planet->Close();
    }

    // 3. Host material selection: corpus body refuses foreign orbit maps and selects MI_SC_PlanetGround when
    //    /Game/SC/Planet is prepared, and falls back to plain rock when the prepared folder is missing.
    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    const bool bHasPreparedPlanet = FPackageName::DoesPackageExist(TEXT("/Game/SC/Planet/MI_SC_PlanetGround"));
    {
        const TSharedRef<FJsonObject> Res = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson());
        if (!TestTrue(TEXT("load corpus for prepared ground check"), Res->GetBoolField(TEXT("ok")))) return false;
        AUCPlanetHost* Host = AUCPlanetHost::Find(World);
        if (!TestTrue(TEXT("corpus settled"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;

        const TSharedRef<FJsonObject> Status = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        const FString Kind = Status->GetStringField(TEXT("ground_material"));
        const bool bOrbitMatched = Status->GetBoolField(TEXT("orbit_maps_matched"));
        if (bHasPreparedPlanet)
        {
            TestEqual(TEXT("corpus body uses prepared MI_SC_PlanetGround without foreign orbit maps"), Kind, FString(TEXT("planet_ground")));
            TestFalse(TEXT("corpus body rejects foreign prepared orbit maps"), bOrbitMatched);
        }
        else
        {
            TestEqual(TEXT("without prepared folder, fallback material is reported"), Kind, FString(TEXT("fallback")));
            TestFalse(TEXT("no orbit maps matched without prepared folder"), bOrbitMatched);
        }

        // Verify every drawn host component carries valid 3-slot CustomPrimitiveData (GroundOffsetX/Y/Z in [0, P)).
        TArray<AUCPlanetHost::FDrawnTileInfo> Drawn;
        Host->GetDrawnTiles(Drawn);
        TestTrue(TEXT("tiles drawn for ground material check"), !Drawn.IsEmpty());
        const float PeriodM = float(SCTerrainTile::PeriodMm) / 1000.f;
        for (const AUCPlanetHost::FDrawnTileInfo& Info : Drawn)
        {
            const TArray<float>& Cpd = Info.Component->GetCustomPrimitiveData().Data;
            if (!TestEqual(TEXT("tile has 3 custom primitive data offsets (X,Y,Z)"), Cpd.Num(), 3)) break;
            for (int32 Slot = 0; Slot < 3; ++Slot)
            {
                TestTrue(TEXT("GroundOffset in [0, P)"), Cpd[Slot] >= 0.f && Cpd[Slot] < PeriodM);
            }
        }
        UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    }

    // 4. Missing prepared folder falls back cleanly to plain rock ("fallback").
    {
        const TSharedRef<FJsonObject> Res = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson());
        if (!TestTrue(TEXT("load corpus for fallback check"), Res->GetBoolField(TEXT("ok")))) return false;
        AUCPlanetHost* Host = AUCPlanetHost::Find(World);
        Host->SetGroundContentRootForTest(TEXT("/Game/SC/PlanetMissingForTest"));
        if (!TestTrue(TEXT("fallback corpus settled"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;
        const TSharedRef<FJsonObject> Status = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
        TestEqual(TEXT("missing prepared folder reports fallback"), Status->GetStringField(TEXT("ground_material")), FString(TEXT("fallback")));
        TestFalse(TEXT("missing prepared folder orbit_maps_matched=false"), Status->GetBoolField(TEXT("orbit_maps_matched")));
        UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    }

    TestEqual(TEXT("zero open handles after ground material test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetPoseWaitIdentityTest, "UnrealCitizen.Planet.PoseWaitIdentity", HostTestFlags)
bool FUCPlanetPoseWaitIdentityTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    const TSharedRef<FJsonObject> Loaded = UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson());
    if (!TestTrue(TEXT("loaded corpus for pose wait test"), Loaded->GetBoolField(TEXT("ok")))) return false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!TestNotNull(TEXT("host exists"), Host)) return false;

    // 1. Own pose wait stays pending until settled, then succeeds with ok:true.
    const TSharedRef<FJsonObject> P1 = UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 15000.0));
    if (!TestTrue(TEXT("pose 1 accepted"), P1->GetBoolField(TEXT("ok")))) return false;
    const uint64 LoadId1 = Host->GetLoadId();
    const uint64 PoseId1 = Host->GetPoseId();
    const double Start1 = FPlatformTime::Seconds();

    TestFalse(TEXT("pose 1 wait stays pending while unsettled"),
              UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId1, Start1, false).IsValid());

    if (!TestTrue(TEXT("pose 1 settled"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;
    const TSharedPtr<FJsonObject> Done1 = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId1, Start1, false);
    if (TestTrue(TEXT("pose 1 wait replies when settled"), Done1.IsValid()))
    {
        TestTrue(TEXT("pose 1 reply ok"), Done1->GetBoolField(TEXT("ok")));
        TestTrue(TEXT("pose 1 reply carries waited_s"), Done1->HasField(TEXT("waited_s")));
    }

    // 2. A newer /planet/pose supersedes the older waiting request with a one-line refusal.
    TestTrue(TEXT("pose 2 accepted"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(10.0, 20.0, 15000.0))->GetBoolField(TEXT("ok")));
    const uint64 PoseId2 = Host->GetPoseId();
    TestTrue(TEXT("pose 3 accepted"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(-15.0, 60.0, 15000.0))->GetBoolField(TEXT("ok")));
    const uint64 PoseId3 = Host->GetPoseId();
    TestTrue(TEXT("pose id incremented"), PoseId3 > PoseId2);

    const TSharedPtr<FJsonObject> Superseded = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId2, Start1, false);
    if (TestTrue(TEXT("superseded wait replies immediately"), Superseded.IsValid()))
    {
        TestFalse(TEXT("superseded wait returns ok=false"), Superseded->GetBoolField(TEXT("ok")));
        const FString Err = Superseded->GetStringField(TEXT("error"));
        TestTrue(TEXT("superseded error is non-empty single line"), !Err.IsEmpty() && !Err.Contains(TEXT("\n")));
    }
    if (!TestTrue(TEXT("pose 3 settled"), PumpUntil(Host, [Host] { return Host->IsSettled(); }))) return false;
    const TSharedPtr<FJsonObject> Done3 = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId3, Start1, false);
    TestTrue(TEXT("newer pose 3 still succeeds"), Done3.IsValid() && Done3->GetBoolField(TEXT("ok")));

    // 3. Unloading fails an outstanding wait with a one-line refusal.
    TestTrue(TEXT("pose 4 accepted"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(5.0, 5.0, 15000.0))->GetBoolField(TEXT("ok")));
    const uint64 PoseId4 = Host->GetPoseId();
    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    const TSharedPtr<FJsonObject> UnloadedReply = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId4, Start1, false);
    if (TestTrue(TEXT("unloaded wait replies immediately"), UnloadedReply.IsValid()))
    {
        TestFalse(TEXT("unloaded wait returns ok=false"), UnloadedReply->GetBoolField(TEXT("ok")));
        const FString Err = UnloadedReply->GetStringField(TEXT("error"));
        TestTrue(TEXT("unloaded error is non-empty single line"), !Err.IsEmpty() && !Err.Contains(TEXT("\n")));
    }

    // 4. Unload + reload + new pose (same numeric PoseId == 1!) must STILL fail the old wait from LoadId1.
    if (!TestTrue(TEXT("reloaded corpus"), UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson())->GetBoolField(TEXT("ok"))))
        return false;
    AUCPlanetHost* Host2 = AUCPlanetHost::Find(World);
    TestTrue(TEXT("new load has new LoadId"), Host2 && Host2->GetLoadId() != LoadId1);
    TestTrue(TEXT("new pose on host 2"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 15000.0))->GetBoolField(TEXT("ok")));
    TestEqual(TEXT("host 2 PoseId matches LoadId1's first PoseId numerically"), Host2->GetPoseId(), PoseId1);
    PumpUntil(Host2, [Host2] { return Host2->IsSettled(); });

    const TSharedPtr<FJsonObject> ReplacedReply = UCPlanetRpc::PollPoseWait(World, LoadId1, PoseId1, Start1, false);
    if (TestTrue(TEXT("replaced-planet wait replies immediately"), ReplacedReply.IsValid()))
    {
        TestFalse(TEXT("old load's wait must NOT succeed on a new planet"), ReplacedReply->GetBoolField(TEXT("ok")));
        const FString Err = ReplacedReply->GetStringField(TEXT("error"));
        TestTrue(TEXT("replaced error is non-empty single line"), !Err.IsEmpty() && !Err.Contains(TEXT("\n")));
    }

    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    TestEqual(TEXT("zero open handles after pose wait test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetFailedTileBackoffTest, "UnrealCitizen.Planet.FailedTileBackoff", HostTestFlags)
bool FUCPlanetFailedTileBackoffTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    if (!TestTrue(TEXT("loaded corpus"), UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson())->GetBoolField(TEXT("ok"))))
        return false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!TestNotNull(TEXT("host exists"), Host)) return false;

    // At 30 km altitude on the 10 km body (> 1.5 * 15.7 km root edge), root {0,0,0,0} does not split and stays a wanted leaf.
    if (!TestTrue(TEXT("high orbit pose set"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 30000.0))->GetBoolField(TEXT("ok"))))
        return false;
    const FSCPlanetNode FailingRoot{0, 0, 0, 0};
    Host->SetTileFailFilterForTest([FailingRoot](const FSCPlanetNode& N) { return N == FailingRoot; });

    // Wait for bake ready and first attempt to run and fail.
    if (!TestTrue(TEXT("first failure recorded"), PumpUntil(Host, [Host, FailingRoot] {
            return Host->IsBakeReady() && Host->GetWorkerLaunchCountForTest(FailingRoot) >= 1;
        })))
        return false;
    Host->WaitForInFlightTasksForTest();
    Host->StepHost(0.016f); // harvests the 1st failure and records back-off (0.5 s)

    // Next frame immediately: must NOT request the failed tile again.
    Host->StepHost(0.016f);
    TestEqual(TEXT("failed tile not retried on next frame"), Host->GetWorkerLaunchCountForTest(FailingRoot), 1);
    TestEqual(TEXT("not given up after 1 failure"), Host->GetFailedTileCount(), 0);

    // Advance past 0.5 s back-off -> 2nd attempt runs and fails, then stays backed off immediately.
    Host->AdvanceClockForTest(0.6);
    Host->StepHost(0.016f);
    TestEqual(TEXT("retried once after 0.5 s back-off"), Host->GetWorkerLaunchCountForTest(FailingRoot), 2);
    Host->WaitForInFlightTasksForTest();
    Host->StepHost(0.016f); // harvests 2nd failure (1.0 s back-off)
    Host->StepHost(0.016f); // immediate next frame must not retry
    TestEqual(TEXT("not retried immediately after 2nd failure"), Host->GetWorkerLaunchCountForTest(FailingRoot), 2);
    TestEqual(TEXT("not given up after 2 failures"), Host->GetFailedTileCount(), 0);

    // Advance past 1.0 s back-off -> 3rd attempt runs, fails, and is permanently given up.
    Host->AdvanceClockForTest(1.1);
    Host->StepHost(0.016f);
    TestEqual(TEXT("3rd attempt launched after 1.0 s back-off"), Host->GetWorkerLaunchCountForTest(FailingRoot), 3);
    Host->WaitForInFlightTasksForTest();
    Host->StepHost(0.016f);

    // Advance clock far ahead and drain the rest of the healthy tiles: FailingRoot must never be retried again,
    // the host must settle cleanly (not wedge /planet/pose wait=true), and /planet/status must report tiles_failed=1.
    Host->AdvanceClockForTest(10.0);
    if (!TestTrue(TEXT("host settles despite a permanently failing tile"), PumpUntil(Host, [Host] { return Host->IsSettled(); })))
        return false;

    TestEqual(TEXT("given-up tile never retried past 3 attempts"), Host->GetWorkerLaunchCountForTest(FailingRoot), 3);
    TestFalse(TEXT("host not busy once settled with given-up tile"), Host->IsBusy());
    const TSharedRef<FJsonObject> Status = UCPlanetRpc::Dispatch(World, TEXT("/planet/status"), MakeShared<FJsonObject>());
    TestEqual(TEXT("/planet/status counts 1 failed tile"), int32(Status->GetNumberField(TEXT("tiles_failed"))), 1);
    TestEqual(TEXT("/planet/status waiting == 0 after give-up"), int32(Status->GetNumberField(TEXT("tiles_waiting"))), 0);

    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    TestEqual(TEXT("zero open handles after backoff test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetObsoleteTileDiscardTest, "UnrealCitizen.Planet.ObsoleteTileDiscard", HostTestFlags)
bool FUCPlanetObsoleteTileDiscardTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FPlanetTestWorld TestWorld;
    UWorld* World = TestWorld.World;
    FEnablePlanetGuard Guard(1);

    if (!TestTrue(TEXT("loaded corpus"), UCPlanetRpc::Dispatch(World, TEXT("/planet/load"), MakeCorpusLoadJson())->GetBoolField(TEXT("ok"))))
        return false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!TestNotNull(TEXT("host exists"), Host)) return false;

    // Set pose low over Face 0 (+X) at 500 m so selection only wants +X and adjacent faces, never the antipode.
    if (!TestTrue(TEXT("initial pose set"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 0.0, 500.0))->GetBoolField(TEXT("ok"))))
        return false;
    if (!TestTrue(TEXT("bake ready"), PumpUntil(Host, [Host] { return Host->IsBakeReady(); }))) return false;

    const FSCPlanetNode ObsoleteRoot{0, 0, 0, 0};
    // Step until workers are launched for +X (Face 0), then let them complete on background threads WITHOUT stepping.
    if (!TestTrue(TEXT("workers launched for +X pose"), PumpUntil(Host, [Host, ObsoleteRoot] {
            return Host->GetWorkerLaunchCountForTest(ObsoleteRoot) > 0;
        })))
        return false;
    Host->WaitForInFlightTasksForTest();

    // Jump camera to the antipode (0, 180, 2 m) on Face 1 (-X): Face 0 (+X) is completely behind the horizon.
    if (!TestTrue(TEXT("antipode pose set"), UCPlanetRpc::Dispatch(World, TEXT("/planet/pose"), MakePoseJson(0.0, 180.0, 2.0))->GetBoolField(TEXT("ok"))))
        return false;

    // Single host step harvests the completed +X tiles, refreshes selection for -X, and discards obsolete tiles BEFORE InstallPlain.
    Host->StepHost(0.016f);
    TestTrue(TEXT("completed obsolete tiles were discarded before install"), Host->GetDiscardedObsoleteCountForTest() >= 1);
    TestFalse(TEXT("obsolete +X tile was never passed to InstallPlain"), Host->WasNodeInstalledForTest(ObsoleteRoot));

    UCPlanetRpc::Dispatch(World, TEXT("/planet/unload"), MakeShared<FJsonObject>());
    TestEqual(TEXT("zero open handles after obsolete discard test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}
#endif
