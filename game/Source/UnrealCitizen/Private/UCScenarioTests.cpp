// WP-O1-4: scenario definitions, the prep step's records and when the game refuses to run one.
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SCArchive.h"
#include "SCSceneManifest.h"
#include "SCViewerSubsystem.h"
#include "UCScenario.h"
#include "Cargo/SCCargoFxMapping.h"
#include "Cargo/SCCargoTestArchive.h"
#include "UCScenarioSubsystem.h"
#include "UCSettings.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
const TCHAR* Hangar = TEXT("Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_xltop_001.socpak");
const TCHAR* C2Seat = TEXT("child/25:CRUS_Starlifter_SCItem_Seat_Pilot/pilot_sit_pos");
/** WP-F8 §8: every first-person definition names a start seat — a test definition gets the C2 pilot seat unless it names
 *  one (inserted into its player block, or a player block added). */
FString Seated(const FString& Json)
{
    if (Json.Contains(TEXT("\"start_seat\""))) return Json;
    const FString Seat = FString::Printf(TEXT("\"start_seat\": \"%s\""), C2Seat);
    if (Json.Contains(TEXT("\"player\": {}"))) return Json.Replace(TEXT("\"player\": {}"), *FString::Printf(TEXT("\"player\": {%s}"), *Seat));
    if (Json.Contains(TEXT("\"player\": {"))) return Json.Replace(TEXT("\"player\": {"), *FString::Printf(TEXT("\"player\": {%s, "), *Seat));
    if (Json.Contains(TEXT("\"player\""))) return Json;
    return Json.LeftChop(1) + FString::Printf(TEXT(", \"player\": {%s}}"), *Seat);
}
FString Definition(const FString& Extra)
{
    return Seated(FString::Printf(TEXT("{\"name\": \"T\", \"environment\": \"%s\", \"vehicle\": \"CRUS_Starlifter_C2\"%s}"), Hangar, *Extra));
}
FString Cargo(const FString& Ship, const FString& Environment, bool bSpace = false)
{
    // The least drone a cargo setup reads with (FSCCargoScenario::Parse).
    return FString::Printf(TEXT("{\"name\": \"c\", \"ship\": \"%s\", \"environment\": \"%s\"%s, \"drone\": {\"tractor_beam\": {\"record\": \"EntityClassDefinition.synthetic_tool\", ")
                           TEXT("\"action\": \"Beam\"}, \"flight\": {\"max_speed_m_s\": 10, \"max_accel_m_s2\": 12, \"max_jerk_m_s3\": 30}}}"), *Ship, *Environment,
                           bSpace ? TEXT(", \"space\": true") : TEXT(""));
}

// WP-F10: a definition v2 over three synthetic environments and a route binding them (the route's spelling, Data/ first).
const TCHAR* EnvA = TEXT("Data/ObjectContainers/t/a/env_a.socpak");
const TCHAR* EnvB = TEXT("Data/ObjectContainers/t/b/env_b.socpak");
const TCHAR* EnvC = TEXT("Data/ObjectContainers/t/c/env_c.socpak");
const TCHAR* PilotC2 = TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"landing_area\": \"bbbb-1\", \"pilot\": true}");
const TCHAR* SecondC2 = TEXT("{\"vehicle\": \"crus_starlifter_c2\", \"landing_area\": \"aaaa-1\"}");
const TCHAR* GolemC = TEXT("{\"vehicle\": \"DRAK_Golem\", \"landing_area\": \"cccc-1\"}");
/** Environments A, B, C, the game starting in B, the route, and Extra (placements and the rest). */
FString V2(const FString& Extra, const FString& Environments = FString())
{
    const FString List = Environments.IsEmpty() ? FString::Printf(TEXT("\"%s\", \"%s\", \"%s\""), EnvA, EnvB, EnvC) : Environments;
    return Seated(FString::Printf(TEXT("{\"name\": \"T\", \"vehicle\": \"CRUS_Starlifter_C2\", \"environments\": [%s], \"start_environment\": 1, ")
                           TEXT("\"world\": \"World/test-route.json\"%s}"), *List, *Extra));
}
FString Placements(const FString& Items)
{
    return TEXT(", \"placements\": [") + Items + TEXT("]");
}
/** A route binding A, B and C (and, with Extra, another environment), with a landing area in each and one in an
 *  environment no frame binds. */
FString Route(const FString& ExtraFrame = FString())
{
    return FString::Printf(TEXT("{\"name\": \"r\", \"frames\": [{\"kind\": \"Star\"}, {\"environment\": \"%s\"}, {\"environment\": \"%s\"}, ")
                           TEXT("{\"environment\": \"%s\"}%s], \"landing_areas\": [{\"environment\": \"%s\", \"guid\": \"aaaa-1\"}, ")
                           TEXT("{\"environment\": \"%s\", \"guid\": \"bbbb-1\"}, {\"environment\": \"%s\", \"guid\": \"cccc-1\"}, ")
                           TEXT("{\"environment\": \"Data/ObjectContainers/t/x/unlisted.socpak\", \"guid\": \"xxxx-1\"}]}"),
                           EnvA, EnvB, EnvC, *ExtraFrame, EnvA, EnvB, EnvC);
}
/** A synthetic digest per text (64 lowercase hex digits). */
FString DigestOf(const FString& Text)
{
    FString Out;
    for (int32 I = 0; I < 8; ++I) Out += FString::Printf(TEXT("%08x"), FCrc::StrCrc32(*FString::Printf(TEXT("%d|%s"), I, *Text)));
    return Out;
}
/** A digest for exactly the levels the record names. */
void Digest(FUCPrepared& R)
{
    R.LevelDigests.Reset();
    for (const FString& Level : R.NamedLevels()) R.LevelDigests.Add(Level, DigestOf(Level));
}
/** A complete format-35 record of a parsed definition, as the prep step writes it (synthetic digests). AreaEnvironment: each
 *  placement's landing area -> its environment's index (the route's answer). */
FUCPrepared Complete(const FUCScenario& S, const FString& Id, const TMap<FString, int32>& AreaEnvironment = {})
{
    FUCPrepared R;
    R.Format = FUCPrepared::RecordFormat;
    R.Scenario = Id;
    R.Definition = S.Json;
    R.CargoDefinition = S.CargoJson;
    if (!S.CargoJson.IsEmpty()) R.TractorRecordJson = SCCargoTestTractorRecord();
    for (int32 I = 0; I < S.Environments.Num(); ++I)
    {
        FUCPrepared::FEnvironmentEntry& E = R.Environments.AddDefaulted_GetRef();
        E.Source = S.Environments[I];
        E.Level = USCViewerSubsystem::EnvironmentLevelPath(E.Source);
        E.Pack = FUCPrepared::EnvironmentPackPath(Id, I);
        E.PackDigest = DigestOf(E.Pack);
        E.TranslationCm = FVector(12.5, -3.0, 0.25 * I);
        E.Rigs = TEXT("open");
        E.ShipBay = I == 0 ? TEXT("ShipBay_01") : TEXT("");
    }
    const TArray<FString> Classes = S.VehicleClasses();
    for (int32 I = 0; I < Classes.Num(); ++I)
    {
        FUCPrepared::FVehicleEntry& V = R.Vehicles.AddDefaulted_GetRef();
        V.Record = Classes[I];
        V.PaintKey = I == 0 && !S.HasDefaultSkin() ? TEXT("crus_starlifter_pirate_0123abcd") : TEXT("");
        V.Level = FUCPrepared::VehicleLevelPath(V.Record, V.PaintKey);
        V.Pack = FUCPrepared::VehiclePackPath(Id, I);
        V.PackDigest = DigestOf(V.Pack);
    }
    if (!S.World.IsEmpty())
        R.World = FUCPrepared::FWorldEntry{S.World, DigestOf(S.World), FUCPrepared::WorldPackPath(Id), DigestOf(FUCPrepared::WorldPackPath(Id))};
    // WP-F8 §3.5 (finding r10-12): the actor pack and a bundle in every record, worldless ones included, the bundle's inputs
    // from the record's one rule (BundleInputs: [world] + environments + vehicles + actor), never listed here.
    R.Actor = FUCPrepared::FActorEntry{FUCPrepared::ActorPackPath(Id), DigestOf(FUCPrepared::ActorPackPath(Id))};
    R.Bundle = FUCPrepared::FBundleEntry{FUCPrepared::BundlePackPath(Id), DigestOf(FUCPrepared::BundlePackPath(Id)), R.BundleInputs()};
    for (int32 I = 0; I < S.Placements.Num(); ++I)
    {
        const FUCScenario::FPlacement& D = S.Placements[I];
        FUCPrepared::FPlacementEntry& P = R.Placements.AddDefaulted_GetRef();
        P.Id = I;
        P.Vehicle = D.Vehicle;
        P.VehicleIndex = Classes.IndexOfByPredicate([&](const FString& C) { return C.Equals(D.Vehicle, ESearchCase::IgnoreCase); });
        P.LandingArea = D.LandingArea;
        P.EnvironmentIndex = AreaEnvironment.FindRef(D.LandingArea);
        P.Environment = S.Environments[P.EnvironmentIndex];
        P.Pad = FString::Printf(TEXT("interior/%d:mount/%s"), P.EnvironmentIndex, *D.LandingArea);
        P.bPilot = D.bPilot;
    }
    if (S.Environments.IsValidIndex(S.StartEnvironment))
    {
        R.EnvironmentLevel = R.Environments[S.StartEnvironment].Level;
        R.EnvironmentPackDigest = R.Environments[S.StartEnvironment].PackDigest;
    }
    R.VehicleLevel = R.Vehicles[0].Level;
    R.VehiclePackDigest = R.Vehicles[0].PackDigest;
    R.PlayerLevel = S.PlayerLevel();
    R.TraversalClips = USCViewerSubsystem::TraversalClipsPath(R.PlayerLevel, R.VehicleLevel, R.EnvironmentLevel);
    R.Archive = TEXT("build");
    R.ProvenanceArchive = TEXT("build");
    R.ProvenanceWriter = DigestOf(TEXT("scviewer.exe"));
    R.ProvenanceStampFormat = FUCPrepared::StampFormat;
    R.PreparedAt = TEXT("2026-12-01T00:00:00.000Z");
    if (S.TerrainMesh)
        R.TerrainLevel = FUCPrepared::FTerrainLevelEntry{FUCPrepared::TerrainLevelPath(R.Scenario, S.TerrainMesh->Frame, S.TerrainMesh->Texels), S.TerrainMesh->Frame,
                                                         DigestOf(TEXT("terrain.glb"))};
    // WP-F8 §8 (note i29): the prepared start its definition asks for (a seated start; the exit for a standing one or a witness).
    if (!S.StartSeat.IsEmpty())
    {
        FUCPrepared::FPlayerStartEntry P;
        P.Seat = S.StartSeat;
        P.Mode = S.StartMode;
        P.bExit = S.StartMode == TEXT("standing") || S.bExitWitness;
        R.PlayerStart = P;
    }
    Digest(R);
    return R;
}

// WP-F10 PR 2: a route with structured frame paths (star S, body S/B with a terrain entry, city S/B/C binding A, a station
// S/X binding B and its interior S/X/Y binding C), the landing areas of Route().
FString Seg(const TCHAR* Name, const TCHAR* Kind = TEXT("Container"))
{
    return FString::Printf(TEXT("{\"kind\": \"%s\", \"name\": \"%s\", \"occurrence\": 0}"), Kind, Name);
}
FString TerrainRoute(bool bTerrain = true)
{
    const FString S = Seg(TEXT("S")), B = Seg(TEXT("B")), C = Seg(TEXT("C")), X = Seg(TEXT("X")), Y = Seg(TEXT("y-guid"), TEXT("Entity"));
    return FString::Printf(TEXT("{\"name\": \"r\", \"frames\": [{\"path\": [%s], \"kind\": \"Star\"}, {\"path\": [%s, %s], \"kind\": \"Body\"}, ")
                           TEXT("{\"path\": [%s, %s, %s], \"kind\": \"City\", \"environment\": \"%s\"}, {\"path\": [%s, %s], \"kind\": \"Station\", \"environment\": \"%s\"}, ")
                           TEXT("{\"path\": [%s, %s, %s], \"kind\": \"Interior\", \"environment\": \"%s\"}], ")
                           TEXT("\"landing_areas\": [{\"environment\": \"%s\", \"guid\": \"aaaa-1\"}, {\"environment\": \"%s\", \"guid\": \"bbbb-1\"}, ")
                           TEXT("{\"environment\": \"%s\", \"guid\": \"cccc-1\"}]%s}"),
                           *S, *S, *B, *S, *B, *C, EnvA, *S, *X, EnvB, *S, *X, *Y, EnvC, EnvA, EnvB, EnvC,
                           bTerrain ? *FString::Printf(TEXT(", \"terrain\": [[%s, %s]]"), *S, *B) : TEXT(""));
}
FString TerrainMesh(const FString& Frame, const FString& Rest = TEXT(", \"texels\": 16"))
{
    return FString::Printf(TEXT(", \"terrain_mesh\": {\"frame\": [%s]%s}"), *Frame, *Rest);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCScenarioValleyTest, "SCBridge.Scenario.Valley",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCScenarioValleyTest::RunTest(const FString&)
{
    // WP-W6: "valley" in the definition, the one environment "<id>.valley" of the record.
    const FString Key = TEXT("{\"seed\":1,\"body\":\"Data/a/body.socpak\",\"geology\":2,\"soil\":3,\"region\":1,\"height_mm\":1899000,")
                        TEXT("\"temperature_mc\":-10400,\"rain_mm\":1187,\"soil_mm\":2000,\"season_ppm\":500000}");
    const auto With = [](const FString& Valley, const FString& Extra = FString()) {
        return Seated(FString::Printf(TEXT("{\"name\": \"T\", \"vehicle\": \"CRUS_Starlifter_C2\", \"valley\": %s%s}"), *Valley, *Extra));
    };
    FUCScenario S;
    FString Error;
    if (!TestTrue(TEXT("a definition with a valley: ") + Error, FUCScenario::Parse(TEXT("t"), With(Key.Replace(TEXT("Data/a/"), TEXT("Data\\\\a\\\\"))), FString(), S, Error)))
        return false;
    TestTrue(TEXT("its one environment, loaded at the start"), S.Environments.Num() == 1 && S.Environments[0] == TEXT("t.valley") && S.Environment == TEXT("t.valley"));
    TestEqual(TEXT("its key, in the order of the brief"), S.Valley->KeyJson(), Key);
    const FUCPrepared R = Complete(S, TEXT("t"));
    TestEqual(TEXT("its record runs"), R.Problem(nullptr, [](const FString&) { return true; }), FString());

    const auto Refused = [&](const FString& What, const FString& Json) {
        FUCScenario X;
        TestFalse(What + TEXT(" is refused"), FUCScenario::Parse(TEXT("t"), Json, FString(), X, Error));
    };
    Refused(TEXT("a valley beside an environment"), With(Key, FString::Printf(TEXT(", \"environment\": \"%s\""), Hangar)));
    Refused(TEXT("a valley beside environments"), With(Key, TEXT(", \"environments\": []")));
    Refused(TEXT("a valley on a route"), With(Key, TEXT(", \"world\": \"World/test-route.json\"")));
    Refused(TEXT("a valley that is no object"), With(TEXT("[]")));
    Refused(TEXT("a value missing"), With(Key.Replace(TEXT("\"soil_mm\":2000,"), TEXT(""))));
    Refused(TEXT("an unknown key"), With(Key.Replace(TEXT("{"), TEXT("{\"wind\":1,"))));
    Refused(TEXT("a body that is no object container"), With(Key.Replace(TEXT(".socpak"), TEXT(".xml"))));
    for (const TCHAR* Value : {TEXT("\"seed\":-1"), TEXT("\"soil\":64"), TEXT("\"region\":64"), TEXT("\"rain_mm\":-1"), TEXT("\"soil_mm\":1.5"),
                               TEXT("\"height_mm\":\"high\""), TEXT("\"season_ppm\":1000001")})
    {
        FString Name, Rest;
        FString(Value).Split(TEXT(":"), &Name, &Rest);
        const int32 At = Key.Find(Name + TEXT(":"), ESearchCase::CaseSensitive);
        int32 End = At;
        while (Key[End] != TEXT(',') && Key[End] != TEXT('}')) ++End;
        Refused(Value, With(Key.Left(At) + Value + Key.Mid(End)));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCScenarioTerrainTest, "SCBridge.Scenario.TerrainMesh",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCScenarioTerrainTest::RunTest(const FString&)
{
    // WP-F10 PR 2 (§2, §3, §8): "terrain_mesh" in the definition, "terrain_level" in the record.
    const FString City = Seg(TEXT("S")) + TEXT(", ") + Seg(TEXT("B")) + TEXT(", ") + Seg(TEXT("C"));
    const FString Pilot = Placements(PilotC2);
    FUCScenario S;
    FString Error;
    if (!TestTrue(TEXT("a definition with terrain_mesh: ") + Error, FUCScenario::Parse(TEXT("t"), V2(Pilot + TerrainMesh(City)), FString(), S, Error))) return false;
    TestTrue(TEXT("... its frame and texels"), S.TerrainMesh && S.TerrainMesh->Frame.Num() == 3 && S.TerrainMesh->Frame[2].Name == TEXT("C") &&
                                                   S.TerrainMesh->Frame[2].Kind == TEXT("Container") && S.TerrainMesh->Texels == 16);
    TestEqual(TEXT("... its canonical form (WP-F3's path_id)"), FUCScenario::FrameId(S.TerrainMesh->Frame), FString(TEXT("c1:S@0;c1:B@0;c1:C@0;")));
    TestEqual(TEXT("... its --frame JSON"), FUCScenario::FrameJson(S.TerrainMesh->Frame),
              FString(TEXT("[{\"kind\":\"Container\",\"name\":\"S\",\"occurrence\":0},{\"kind\":\"Container\",\"name\":\"B\",\"occurrence\":0},{\"kind\":\"Container\",\"name\":\"C\",\"occurrence\":0}]")));
    TestTrue(TEXT("... checked against its route: ") + Error, S.CheckWorld(TerrainRoute(), Error));
    FUCScenario Plain;
    TestTrue(TEXT("the same definition without terrain_mesh has none"), FUCScenario::Parse(TEXT("t"), V2(Pilot), FString(), Plain, Error) && !Plain.TerrainMesh);

    // Refused definitions.
    auto Refused = [&](const TCHAR* What, const FString& Json) {
        FUCScenario X;
        FString Why;
        const bool bRead = FUCScenario::Parse(TEXT("t"), Json, FString(), X, Why);
        TestFalse(FString(What) + TEXT(" is refused"), bRead);
        if (!bRead) AddInfo(FString(What) + TEXT(": ") + Why);
    };
    Refused(TEXT("terrain_mesh without world"), Definition(TerrainMesh(City)));
    Refused(TEXT("an unknown key inside terrain_mesh"), V2(Pilot + TerrainMesh(City, TEXT(", \"texels\": 16, \"lod\": 2"))));
    Refused(TEXT("an unknown key inside a frame segment"),
            V2(Pilot + TerrainMesh(Seg(TEXT("S")) + TEXT(", {\"kind\": \"Container\", \"name\": \"B\", \"occurrence\": 0, \"guid\": \"x\"}"))));
    Refused(TEXT("a segment kind that is neither Container nor Entity"), V2(Pilot + TerrainMesh(Seg(TEXT("S"), TEXT("Folder")))));
    Refused(TEXT("a segment without its occurrence"), V2(Pilot + TerrainMesh(TEXT("{\"kind\": \"Container\", \"name\": \"S\"}"))));
    Refused(TEXT("an empty frame"), V2(Pilot + TerrainMesh(FString())));
    for (const TCHAR* Texels : {TEXT("0"), TEXT("65"), TEXT("1.5"), TEXT("\"16\""), TEXT("-1")})
        Refused(*FString::Printf(TEXT("texels %s"), Texels), V2(Pilot + TerrainMesh(City, FString::Printf(TEXT(", \"texels\": %s"), Texels))));
    Refused(TEXT("terrain_mesh without texels"), V2(Pilot + TerrainMesh(City, FString())));
    Refused(TEXT("terrain_mesh that is no object"), V2(Pilot + TEXT(", \"terrain_mesh\": [1]")));
    TestTrue(TEXT("texels 1 and 64 read"), FUCScenario::Parse(TEXT("t"), V2(Pilot + TerrainMesh(City, TEXT(", \"texels\": 1"))), FString(), Plain, Error) &&
                                              FUCScenario::Parse(TEXT("t"), V2(Pilot + TerrainMesh(City, TEXT(", \"texels\": 64"))), FString(), Plain, Error));

    // Against the route: the frame is a kept route frame with exactly one terrain body on its parent chain.
    auto RouteRefused = [&](const TCHAR* What, const FString& Frame, const FString& Route) {
        FUCScenario X;
        FString Why;
        if (!TestTrue(FString(What) + TEXT(" parses: ") + Why, FUCScenario::Parse(TEXT("t"), V2(Pilot + TerrainMesh(Frame)), FString(), X, Why))) return;
        const bool bOk = X.CheckWorld(Route, Why);
        TestFalse(FString(What) + TEXT(" is refused by the route"), bOk);
        if (!bOk) AddInfo(FString(What) + TEXT(": ") + Why);
    };
    RouteRefused(TEXT("a frame with no body on its chain (the station)"), Seg(TEXT("S")) + TEXT(", ") + Seg(TEXT("X")), TerrainRoute());
    RouteRefused(TEXT("a body the route lists no terrain for"), City, TerrainRoute(false));
    RouteRefused(TEXT("a frame the route does not keep"), Seg(TEXT("S")) + TEXT(", ") + Seg(TEXT("B")) + TEXT(", ") + Seg(TEXT("Q")), TerrainRoute());
    RouteRefused(TEXT("a frame in another case"), Seg(TEXT("S")) + TEXT(", ") + Seg(TEXT("b")) + TEXT(", ") + Seg(TEXT("C")), TerrainRoute());
    {
        FUCScenario Body;
        TestTrue(TEXT("the body frame itself is its own terrain body: ") + Error,
                 FUCScenario::Parse(TEXT("t"), V2(Pilot + TerrainMesh(Seg(TEXT("S")) + TEXT(", ") + Seg(TEXT("B")))), FString(), Body, Error) &&
                     Body.CheckWorld(TerrainRoute(), Error));
    }

    // The record: terrain_level exactly with terrain_mesh, round trip, the shallow refusals.
    const FUCPrepared R = Complete(S, TEXT("t"), {{TEXT("bbbb-1"), 1}});
    auto All = [](const FString&) { return true; };
    TestEqual(TEXT("a complete terrain record runs"), R.Problem(nullptr, All), FString());
    TestTrue(TEXT("... names the terrain level among its levels"), R.TerrainLevel && R.NamedLevels().Contains(R.TerrainLevel->Level) &&
                                                                      R.LevelDigests.Contains(R.TerrainLevel->Level));
    TestTrue(TEXT("... a level path from the frame and texels: ") + R.TerrainLevel->Level,
             R.TerrainLevel->Level.StartsWith(FString::Printf(TEXT("/Game/SC/Terrain/Maps/%s/C_t16_"), *R.Scenario)) &&
                 R.TerrainLevel->Level != FUCPrepared::TerrainLevelPath(R.Scenario + TEXT("_other"), S.TerrainMesh->Frame, S.TerrainMesh->Texels) &&
                 R.TerrainLevel->Level != FUCPrepared::TerrainLevelPath(R.Scenario, S.TerrainMesh->Frame, 8) &&
                 R.TerrainLevel->Level != FUCPrepared::TerrainLevelPath(R.Scenario, {S.TerrainMesh->Frame[0], S.TerrainMesh->Frame[1]}, 16));
    FUCPrepared Back;
    TestTrue(TEXT("the record round-trips: ") + Error, FUCPrepared::Parse(R.ToJson(), Back, Error));
    TestEqual(TEXT("... as written"), Back.ToJson(), R.ToJson());
    TestTrue(TEXT("... its terrain level"), Back.TerrainLevel && Back.TerrainLevel->Level == R.TerrainLevel->Level &&
                                                Back.TerrainLevel->Frame == S.TerrainMesh->Frame && Back.TerrainLevel->MeshDigest == R.TerrainLevel->MeshDigest);
    TestEqual(TEXT("... it still runs"), Back.Problem(nullptr, All), FString());
    auto ShallowRefused = [&](const TCHAR* What, FUCPrepared Changed, bool bDigest = true) {
        if (bDigest) Digest(Changed);
        const FString Why = Changed.Problem(nullptr, All);
        TestFalse(FString(What) + TEXT(" is refused"), Why.IsEmpty());
        if (!Why.IsEmpty()) AddInfo(FString(What) + TEXT(": ") + Why);
    };
    {
        FUCPrepared X = R;
        X.TerrainLevel.Reset();
        ShallowRefused(TEXT("no terrain_level though the definition names a terrain_mesh"), X);
        X = R;
        X.TerrainLevel->Frame.Pop();
        ShallowRefused(TEXT("a substituted terrain_level.frame (the body's)"), X);
        X = R;
        X.TerrainLevel->Level = FUCPrepared::TerrainLevelPath(R.Scenario, S.TerrainMesh->Frame, 8);
        ShallowRefused(TEXT("the terrain level of another texels"), X);
        X = R;
        X.TerrainLevel->Level = FUCPrepared::TerrainLevelPath(TEXT("another_scenario"), S.TerrainMesh->Frame, S.TerrainMesh->Texels);
        ShallowRefused(TEXT("another scenario's terrain level (WP-F8 §8, finding r11-1)"), X);
        X = R;
        X.TerrainLevel->MeshDigest = TEXT("not-a-digest");
        ShallowRefused(TEXT("a mesh digest that is none"), X);
        X = R;
        X.LevelDigests.Remove(X.TerrainLevel->Level);
        ShallowRefused(TEXT("no level digest for the terrain level"), X, false);
        TestTrue(TEXT("a missing terrain level"), R.Problem(nullptr, [&](const FString& L) { return L != R.TerrainLevel->Level; }).Contains(R.TerrainLevel->Level));
        // The definition copy without terrain_mesh, its record keeping a terrain level.
        FUCScenario Without;
        TestTrue(TEXT("the definition without its terrain_mesh"), FUCScenario::Parse(TEXT("t"), V2(Pilot), FString(), Without, Error));
        X = Complete(Without, TEXT("t"), {{TEXT("bbbb-1"), 1}});
        TestEqual(TEXT("... runs without a terrain level"), X.Problem(nullptr, All), FString());
        X.TerrainLevel = R.TerrainLevel;
        ShallowRefused(TEXT("a terrain_level the definition does not name"), X);
    }
    TestFalse(TEXT("a terrain_level whose frame segment has an unknown key does not read"),
              FUCPrepared::Parse(R.ToJson().Replace(TEXT("\"occurrence\": 0"), TEXT("\"occurrence\": 0, \"x\": 1")), Back, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCScenarioParseTest, "SCBridge.Scenario.Parse",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCScenarioParseTest::RunTest(const FString&)
{
    FUCScenario S;
    FString Error;
    TestTrue(TEXT("a full definition reads"),
             FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"skin\": \"Pirate\", \"player\": {\"camera\": \"first\", \"start\": \"Pilot\"}, \"music\": \"m1\"")),
                                FString(), S, Error));
    TestEqual(TEXT("vehicle"), S.Vehicle, FString(TEXT("CRUS_Starlifter_C2")));
    TestEqual(TEXT("skin"), S.Skin, FString(TEXT("Pirate")));
    TestEqual(TEXT("start"), S.Start, FString(TEXT("Pilot")));
    TestEqual(TEXT("music"), S.Music, FString(TEXT("m1")));
    TestEqual(TEXT("camera defaults to first"), (FUCScenario::Parse(TEXT("t"), Definition(TEXT("")), FString(), S, Error), S.Camera), FString(TEXT("first")));
    TestTrue(TEXT("... the body defaults to the exporter's, all weapons, spares"),
             S.PlayerGender.IsEmpty() && S.PlayerLoadout.IsEmpty() && S.PlayerWeapons.IsEmpty() && S.bPlayerSpares);
    TestTrue(TEXT("a body"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"gender\": \"female\", \"loadout\": \"Data\\\\Scripts\\\\L.xml\", ")
                                                                    TEXT("\"weapons\": [\"behr_rifle_ballistic_01\", \" gmni_lmg \"], \"spares\": false}")),
                                                 FString(), S, Error));
    TestEqual(TEXT("... gender"), S.PlayerGender, FString(TEXT("female")));
    TestEqual(TEXT("... loadout, slashes normalised"), S.PlayerLoadout, FString(TEXT("Data/Scripts/L.xml")));
    TestEqual(TEXT("... weapons"), FString::Join(S.PlayerWeapons, TEXT(",")), FString(TEXT("behr_rifle_ballistic_01,gmni_lmg")));
    TestFalse(TEXT("... spares"), S.bPlayerSpares);
    TestFalse(TEXT("weapons that are no list"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"weapons\": \"x\"}")), FString(), S, Error));
    TestFalse(TEXT("two weapons in one entry"),
              FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"weapons\": [\"behr_smg_ballistic_01,behr_sniper_ballistic_01\"]}")), FString(), S, Error));
    TestFalse(TEXT("a weapon that is no name"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"weapons\": [1]}")), FString(), S, Error));
    TestFalse(TEXT("a player block that is no object"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": [{\"gender\": \"female\"}]")), FString(), S, Error));
    TestFalse(TEXT("a loadout that is no string"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"loadout\": 3}")), FString(), S, Error));
    TestFalse(TEXT("a gender that is no string"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"gender\": true}")), FString(), S, Error));
    TestFalse(TEXT("spares that are no boolean"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"spares\": \"no\"}")), FString(), S, Error));

    TestFalse(TEXT("no vehicle"), FUCScenario::Parse(TEXT("t"), TEXT("{\"name\": \"x\"}"), FString(), S, Error));
    TestFalse(TEXT("an environment that is no object container"),
              FUCScenario::Parse(TEXT("t"), TEXT("{\"vehicle\": \"V\", \"environment\": \"out/hangars/x\"}"), FString(), S, Error));
    TestFalse(TEXT("an unknown camera"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"camera\": \"top\"}")), FString(), S, Error));
    TestFalse(TEXT("a start without first person"),
              FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"camera\": \"orbit\", \"start\": \"Pilot\"}")), FString(), S, Error));

    // The cargo setup's grids are chosen for its ship and environment.
    const FString WithCargo = Definition(TEXT(", \"cargo\": \"c\""));
    TestTrue(TEXT("a cargo setup for the scenario's ship and hangar"), FUCScenario::Parse(TEXT("t"), WithCargo, Cargo(TEXT("CRUS_Starlifter_C2"), Hangar), S, Error));
    TestEqual(TEXT("the cargo setup is kept as read"), S.CargoJson, Cargo(TEXT("CRUS_Starlifter_C2"), Hangar));
    TestTrue(TEXT("... the path's slashes do not matter (backslashes, JSON-escaped)"),
             FUCScenario::Parse(TEXT("t"), WithCargo, Cargo(TEXT("crus_starlifter_c2"), FString(Hangar).Replace(TEXT("/"), TEXT("\\\\"))), S, Error));
    TestFalse(TEXT("a cargo setup for another ship"), FUCScenario::Parse(TEXT("t"), WithCargo, Cargo(TEXT("DRAK_Golem"), Hangar), S, Error));
    TestTrue(TEXT("... the error names both"), Error.Contains(TEXT("DRAK_Golem")) && Error.Contains(TEXT("CRUS_Starlifter_C2")));
    TestFalse(TEXT("a cargo setup for another hangar"),
              FUCScenario::Parse(TEXT("t"), WithCargo, Cargo(TEXT("CRUS_Starlifter_C2"), TEXT("Data/ObjectContainers/x/y.socpak")), S, Error));
    TestFalse(TEXT("a cargo setup in space with an environment"),
              FUCScenario::Parse(TEXT("t"), WithCargo, Cargo(TEXT("CRUS_Starlifter_C2"), FString(), true), S, Error));
    TestTrue(TEXT("a cargo setup in space without one"),
             FUCScenario::Parse(TEXT("t"), Seated(TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"cargo\": \"c\"}")), Cargo(TEXT("CRUS_Starlifter_C2"), FString(), true), S, Error));
    TestFalse(TEXT("a cargo setup that does not read"), FUCScenario::Parse(TEXT("t"), WithCargo, TEXT("{"), S, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCScenarioFilesTest, "SCBridge.Scenario.ProjectFiles",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCScenarioFilesTest::RunTest(const FString&)
{
    // The project's scenarios read, with their cargo setups.
    FUCScenario S;
    FString Error;
    TestTrue(TEXT("c2_hangar: ") + Error, FUCScenario::Load(TEXT("c2_hangar"), S, Error));
    TestFalse(TEXT("c2_hangar has its cargo setup"), S.CargoJson.IsEmpty());
    // WP-F10: the unversioned definitions keep their meaning (one environment, the start one; no world, no placements).
    const FString C2Hangar = TEXT("Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_xltop_001.socpak");
    TestEqual(TEXT("c2_hangar: its environment"), S.Environment, C2Hangar);
    TestTrue(TEXT("... as a one-item list, started in"), S.Environments.Num() == 1 && S.Environments[0] == C2Hangar && S.StartEnvironment == 0);
    TestTrue(TEXT("... no world, no placements"), S.World.IsEmpty() && S.Placements.IsEmpty());
    TestTrue(TEXT("... its vehicle, skin, camera, start, cargo"), S.Vehicle == TEXT("CRUS_Starlifter_C2") && S.Skin == TEXT("default") && S.Camera == TEXT("first") &&
                                                                      S.Start.IsEmpty() && S.Cargo == TEXT("c2_hangar") && S.Music.IsEmpty());
    TestEqual(TEXT("... one vehicle class"), FString::Join(S.VehicleClasses(), TEXT(",")), FString(TEXT("CRUS_Starlifter_C2")));
    TestTrue(TEXT("... seated in the C2's pilot seat, its exit witnessed"), S.StartSeat == C2Seat && S.StartMode == TEXT("seated") && S.bExitWitness);
    TestTrue(TEXT("golem_showcase: ") + Error, FUCScenario::Load(TEXT("golem_showcase"), S, Error));
    const FString GolemHangar = TEXT("Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_smltop_001.socpak");
    TestEqual(TEXT("golem_showcase: its environment"), S.Environment, GolemHangar);
    TestTrue(TEXT("... as a one-item list, started in"), S.Environments.Num() == 1 && S.Environments[0] == GolemHangar && S.StartEnvironment == 0);
    TestTrue(TEXT("... no world, no placements, no cargo"), S.World.IsEmpty() && S.Placements.IsEmpty() && S.Cargo.IsEmpty());
    TestTrue(TEXT("... its vehicle and body"), S.Vehicle == TEXT("DRAK_Golem") && S.Skin.IsEmpty() &&
                                                   S.PlayerLoadout == TEXT("Data/Scripts/Loadouts/Player/DefaultLoadouts/StarMarine_Marine.xml") &&
                                                   FString::Join(S.PlayerWeapons, TEXT(",")) == TEXT("behr_rifle_ballistic_01"));
    TestTrue(TEXT("... seated in the Golem's pilot seat"), S.StartSeat == TEXT("child/3:DRAK_Golem_SCItem_Seat_Pilot/pos_sit_pilot") && !S.bExitWitness);
    // WP-F10 PR 1: the route scenario (definition v2, its route checked at load). WP-F8 §8: the flight scenario, the Golem
    // the pilot on Green Glade's exterior pad (environment 0), seated in its pilot seat, Lorville's pad free.
    TestTrue(TEXT("phase1_route: ") + Error, FUCScenario::Load(TEXT("phase1_route"), S, Error));
    TestTrue(TEXT("... three environments, started in the first"), S.Environments.Num() == 3 && S.StartEnvironment == 0 && S.Environment == S.Environments[0]);
    TestEqual(TEXT("... its world"), S.World, FString(TEXT("World/phase1-route.json")));
    TestTrue(TEXT("... one placement, the Golem's, the pilot's on Green Glade's pad"),
             S.Placements.Num() == 1 && S.PilotPlacement() == 0 && S.Placements[0].Vehicle == TEXT("DRAK_Golem") &&
                 S.Placements[0].LandingArea == TEXT("46d590e9-f0bf-7437-7d9d-5db8525235b6"));
    TestEqual(TEXT("... one vehicle class"), FString::Join(S.VehicleClasses(), TEXT(",")), FString(TEXT("DRAK_Golem")));
    TestTrue(TEXT("... seated in the Golem's pilot seat"), S.StartSeat == TEXT("child/3:DRAK_Golem_SCItem_Seat_Pilot/pos_sit_pilot") && S.StartMode == TEXT("seated"));
    TestTrue(TEXT("... no cargo, the default skin, first person"), S.Cargo.IsEmpty() && S.HasDefaultSkin() && S.Camera == TEXT("first"));
    TestTrue(TEXT("... its terrain mesh around Lorville, 16 texels (PR 2)"), S.TerrainMesh && S.TerrainMesh->Texels == 16 && S.TerrainMesh->Frame.Num() == 3 &&
                                                                         S.TerrainMesh->Frame.Last().Name == TEXT("ObjectContainer_Lorville_City"));
    // WP-F8 §8: the clearance scenario, the route's former definition (the C2 the pilot in the large hangar, a second C2 at
    // Lorville, the Golem on Green Glade's pad), seated in the C2's pilot seat.
    FUCScenario Route = S;
    TestTrue(TEXT("phase1_clearance: ") + Error, FUCScenario::Load(TEXT("phase1_clearance"), S, Error));
    TestTrue(TEXT("... three environments, started in the third"), S.Environments.Num() == 3 && S.StartEnvironment == 2 && S.Environment == S.Environments[2]);
    TestTrue(TEXT("... three placements, the first the pilot"), S.Placements.Num() == 3 && S.PilotPlacement() == 0);
    TestEqual(TEXT("... two vehicle classes (the C2 once)"), FString::Join(S.VehicleClasses(), TEXT(",")), FString(TEXT("CRUS_Starlifter_C2,DRAK_Golem")));
    TestTrue(TEXT("... seated in the C2's pilot seat"), S.StartSeat == TEXT("child/25:CRUS_Starlifter_SCItem_Seat_Pilot/pilot_sit_pos") && S.StartMode == TEXT("seated"));
    TestTrue(TEXT("... the route's world, environments and terrain mesh"), S.World == Route.World && S.Environments == Route.Environments && S.TerrainMesh &&
                                                                             S.TerrainMesh->Frame == Route.TerrainMesh->Frame && S.TerrainMesh->Texels == Route.TerrainMesh->Texels);
    // WP-W6: the generated valley, its one environment named after it, with the C2 on its meadow and the player in the seat.
    TestTrue(TEXT("valley_meadow: ") + Error, FUCScenario::Load(TEXT("valley_meadow"), S, Error));
    TestTrue(TEXT("... its valley, the one environment"), S.Valley && S.Environments.Num() == 1 && S.Environment == TEXT("valley_meadow.valley"));
    TestTrue(TEXT("... seated in the C2's pilot seat"), S.Vehicle == TEXT("CRUS_Starlifter_C2") && S.StartSeat == C2Seat && S.Camera == TEXT("first"));
    TestFalse(TEXT("a name with a path is refused"), FUCScenario::Load(TEXT("../Cargo/fleet"), S, Error));
    TestFalse(TEXT("a missing scenario"), FUCScenario::Load(TEXT("no_such_scenario"), S, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPreparedTest, "SCBridge.Scenario.PreparedRecord",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCPreparedTest::RunTest(const FString&)
{
    FUCScenario Source;
    FString Error;
    const FString CargoJson = Cargo(TEXT("CRUS_Starlifter_C2"), Hangar);
    TestTrue(TEXT("the source"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"cargo\": \"c\"")), CargoJson, Source, Error));
    FUCPrepared R = Complete(Source, TEXT("t"));
    TestEqual(TEXT("the vehicle level"), R.VehicleLevel, FString(TEXT("/Game/SC/Ships/Maps/CRUS_Starlifter_C2")));
    TestEqual(TEXT("the environment level"), R.EnvironmentLevel, USCViewerSubsystem::EnvironmentLevelPath(Hangar));
    R.CargoFxJson = TEXT("{\"groups\": {\"metal\": {}}}");

    FUCPrepared Back;
    TestTrue(TEXT("the record round-trips"), FUCPrepared::Parse(R.ToJson(), Back, Error));
    TestTrue(TEXT("... its definition byte for byte"), Back.Definition.Equals(R.Definition, ESearchCase::CaseSensitive));
    TestTrue(TEXT("... its cargo setup"), Back.CargoDefinition.Equals(R.CargoDefinition, ESearchCase::CaseSensitive));
    TestEqual(TEXT("... its levels"), Back.VehicleLevel + Back.EnvironmentLevel + Back.PlayerLevel + Back.TraversalClips,
              R.VehicleLevel + R.EnvironmentLevel + R.PlayerLevel + R.TraversalClips);
    TestEqual(TEXT("... its format"), Back.Format, R.Format);
    TestTrue(TEXT("... its tractor record as kept"), Back.TractorRecordJson.Equals(R.TractorRecordJson, ESearchCase::CaseSensitive));
    TestTrue(TEXT("... its cargo effects as kept"), Back.CargoFxJson.Equals(R.CargoFxJson, ESearchCase::CaseSensitive));
    TestEqual(TEXT("... its simulation pack digests (WP-N6b)"), Back.VehiclePackDigest + Back.EnvironmentPackDigest, R.VehiclePackDigest + R.EnvironmentPackDigest);
    TestTrue(TEXT("a level's simulation pack sits beside its .umap"), FUCPrepared::SimPackFile(R.VehicleLevel).EndsWith(TEXT("/Content/SC/Ships/Maps/CRUS_Starlifter_C2.ucpack")));
    TestTrue(TEXT("a box entity's level"), FUCPrepared::CargoLevelPath(TEXT("Carryable_TBO_FL_16SCU")).StartsWith(TEXT("/Game/SC/Cargo/Maps/Carryable_TBO_FL_16SCU_")));
    TestNotEqual(TEXT("... another entity whose name only differs in a character a level name drops"),
                 FUCPrepared::CargoLevelPath(TEXT("Carryable-TBO_FL_16SCU")), FUCPrepared::CargoLevelPath(TEXT("Carryable_TBO_FL_16SCU")));
    TestNotEqual(TEXT("... or only in a trailing space (the export is asked for the name as written)"),
                 FUCPrepared::CargoLevelPath(TEXT("Carryable_TBO_FL_16SCU ")), FUCPrepared::CargoLevelPath(TEXT("Carryable_TBO_FL_16SCU")));
    // Every box entity of the prepared setup has its level in the record.
    {
        FUCPrepared Stocked = R;
        Stocked.CargoDefinition = R.CargoDefinition.LeftChop(1) +
            TEXT(", \"stock\": [{\"grid\": {\"owner\": \"environment\", \"index\": 0}, \"boxes\": [{\"entity\": \"Box_A\", \"commodity\": \"organic\"}]}]}");
        auto Every = [](const FString&) { return true; };
        TestTrue(TEXT("a box entity the record has no level for"), Stocked.Problem(nullptr, Every).Contains(TEXT("Box_A")));
        Stocked.CargoLevels.Add(TEXT("Box_A"), FUCPrepared::CargoLevelPath(TEXT("Box_A")));
        TestTrue(TEXT("... its level without a level digest"), Stocked.Problem(nullptr, Every).Contains(TEXT("level digest")));
        Digest(Stocked);
        TestEqual(TEXT("... with its level: runs"), Stocked.Problem(nullptr, Every), FString());
        FUCPrepared StockedBack;
        TestTrue(TEXT("... its cargo box levels round-trip"), FUCPrepared::Parse(Stocked.ToJson(), StockedBack, Error) &&
                                                                  StockedBack.CargoLevels.FindRef(TEXT("Box_A")) == Stocked.CargoLevels[TEXT("Box_A")]);
        TestTrue(TEXT("... a missing cargo box level"),
                 Stocked.Problem(nullptr, [&](const FString& L) { return L != Stocked.CargoLevels[TEXT("Box_A")]; }).Contains(TEXT("cargo box")));
        FUCPrepared Surplus = Stocked;
        Surplus.CargoLevels.Add(TEXT("Box_B"), FUCPrepared::CargoLevelPath(TEXT("Box_A")));
        TestTrue(TEXT("a mapping the setup does not name"), Surplus.Problem(nullptr, Every).Contains(TEXT("Box_B")));
        FUCPrepared Wrong = Stocked;
        Wrong.CargoLevels[TEXT("Box_A")] = FUCPrepared::CargoLevelPath(TEXT("Box_B"));
        TestTrue(TEXT("a box mapped to another entity's level"), Wrong.Problem(nullptr, Every).Contains(TEXT("Box_A")));
        FUCPrepared NoSetup = Stocked;
        NoSetup.CargoDefinition.Reset();
        NoSetup.Definition = Definition(FString()); // a definition naming no cargo setup either
        TestTrue(TEXT("box levels without a cargo setup"), NoSetup.Problem(nullptr, Every).Contains(TEXT("without a cargo setup")));
        NoSetup.CargoLevels.Reset();
        TestTrue(TEXT("... or a tractor record without one"), NoSetup.Problem(nullptr, Every).Contains(TEXT("without a cargo setup")));
        FUCPrepared Unread = Stocked;
        Unread.CargoDefinition.Reset();
        TestTrue(TEXT("a definition copy naming a cargo setup the record does not carry"), Unread.Problem(nullptr, Every).Contains(TEXT("does not read")));
    }
    // WP-O1-4b-3c: every obstacle entity of the prepared setup has its (ship) level in the record.
    {
        FUCPrepared Rocky = R;
        Rocky.CargoDefinition = R.CargoDefinition.LeftChop(1) + TEXT(", \"obstacles\": [{\"entity\": \"Rock_A\", \"at\": [10, 0, 5]}]}");
        auto Every = [](const FString&) { return true; };
        TestTrue(TEXT("an obstacle the record has no level for"), Rocky.Problem(nullptr, Every).Contains(TEXT("Rock_A")));
        Rocky.ObstacleLevels.Add(TEXT("Rock_A"), USCViewerSubsystem::ShipLevelPath(TEXT("Rock_A")));
        Digest(Rocky);
        TestEqual(TEXT("... with its level: runs"), Rocky.Problem(nullptr, Every), FString());
        FUCPrepared RockyBack;
        TestTrue(TEXT("... its obstacle levels round-trip"), FUCPrepared::Parse(Rocky.ToJson(), RockyBack, Error) &&
                                                                 RockyBack.ObstacleLevels.FindRef(TEXT("Rock_A")) == Rocky.ObstacleLevels[TEXT("Rock_A")]);
        TestTrue(TEXT("... a missing obstacle level"),
                 Rocky.Problem(nullptr, [&](const FString& L) { return L != Rocky.ObstacleLevels[TEXT("Rock_A")]; }).Contains(TEXT("obstacle")));
        FUCPrepared NoSetup = Rocky;
        NoSetup.CargoDefinition.Reset();
        NoSetup.Definition = Definition(FString()); // a definition naming no cargo setup either
        TestTrue(TEXT("obstacle levels without a cargo setup"), NoSetup.Problem(nullptr, Every).Contains(TEXT("without a cargo setup")));
        TestTrue(TEXT("... the obstacle's Garage details not prepared"),
                 Rocky.Problem(nullptr, Every, [](const FString& Ship, bool) { return Ship != TEXT("Rock_A"); }).Contains(TEXT("Garage details of Rock_A")));
        TestTrue(TEXT("... the vehicle's"),
                 Rocky.Problem(nullptr, Every, [](const FString& Ship, bool) { return Ship != TEXT("CRUS_Starlifter_C2"); }).Contains(TEXT("Garage details")));
        TestTrue(TEXT("... the vehicle's row only an obstacle's"),
                 Rocky.Problem(nullptr, Every, [](const FString& Ship, bool bFleetShip) { return !bFleetShip; }).Contains(TEXT("Garage details")));
        FUCPrepared Stray = Rocky;
        Stray.ObstacleLevels.Add(TEXT("Rock_B"), USCViewerSubsystem::ShipLevelPath(TEXT("Rock_B")));
        TestTrue(TEXT("an obstacle mapping the setup does not name"), Stray.Problem(nullptr, Every).Contains(TEXT("Rock_B")));
        FUCPrepared Elsewhere = Rocky;
        Elsewhere.ObstacleLevels[TEXT("Rock_A")] = USCViewerSubsystem::ShipLevelPath(TEXT("Rock_B"));
        TestTrue(TEXT("an obstacle mapped to another level"), Elsewhere.Problem(nullptr, Every).Contains(TEXT("Rock_A")));
    }
    // WP-O1-4b-3c: a scenario's music is its cue in the kept catalogue, with that cue's wave.
    {
        const FString Catalogue = TEXT("[{\"id\": \"bank:1\", \"title\": \"Arrival\", \"authored_name\": \"a\", \"seconds\": 90}, ")
                                  TEXT("{\"id\": \"bank:2\", \"title\": \"Departure\", \"authored_name\": \"d\", \"seconds\": 60}, ")
                                  TEXT("{\"id\": \"bank:3\", \"title\": \"Broken\"}]");
        TestTrue(TEXT("... a row the player leaves out (no length) is no cue"), FUCPrepared::ResolveMusicCue(Catalogue, TEXT("Broken")).IsEmpty());
        TestEqual(TEXT("a cue by id"), FUCPrepared::ResolveMusicCue(Catalogue, TEXT("bank:2")), FString(TEXT("bank:2")));
        TestEqual(TEXT("... by title, ignoring case"), FUCPrepared::ResolveMusicCue(Catalogue, TEXT("arrival")), FString(TEXT("bank:1")));
        TestTrue(TEXT("... none"), FUCPrepared::ResolveMusicCue(Catalogue, TEXT("Nothing")).IsEmpty());
        TestNotEqual(TEXT("cue waves apart"), FUCPrepared::MusicWavePath(TEXT("bank:1")), FUCPrepared::MusicWavePath(TEXT("bank_1")));
        FUCPrepared Tuned = R;
        Tuned.Definition = R.Definition.TrimEnd().LeftChop(1) + TEXT(", \"music\": \"Arrival\"}");
        auto Every = [](const FString&) { return true; };
        TestTrue(TEXT("music not prepared"), Tuned.Problem(nullptr, Every).Contains(TEXT("music")));
        Tuned.MusicCatalogueJson = Catalogue;
        Tuned.MusicWaves.Add(TEXT("bank:2"), FUCPrepared::MusicWavePath(TEXT("bank:2")));
        TestTrue(TEXT("... another cue's wave"), Tuned.Problem(nullptr, Every).Contains(TEXT("music")));
        Tuned.MusicWaves.Add(TEXT("bank:1"), FUCPrepared::MusicWavePath(TEXT("bank:1")));
        TestEqual(TEXT("... its cue's wave: runs"), Tuned.Problem(nullptr, Every), FString());
        FUCPrepared Crossed = Tuned;
        Crossed.MusicWaves[TEXT("bank:2")] = FUCPrepared::MusicWavePath(TEXT("bank:1"));
        TestTrue(TEXT("... a cue mapped to another cue's wave"), Crossed.Problem(nullptr, Every).Contains(TEXT("bank:2")));
        FUCPrepared TunedBack;
        TestTrue(TEXT("... the music round-trips"), FUCPrepared::Parse(Tuned.ToJson(), TunedBack, Error) &&
                                                        TunedBack.MusicCatalogueJson == Catalogue &&
                                                        TunedBack.MusicWaves.FindRef(TEXT("bank:1")) == Tuned.MusicWaves[TEXT("bank:1")]);
    }
    // The drones' lift comes from the kept tractor record alone: one that is missing or does not apply is refused by its name.
    {
        auto Every = [](const FString&) { return true; };
        FUCPrepared NoLift = R;
        NoLift.TractorRecordJson.Reset();
        TestTrue(TEXT("no tractor record"), NoLift.Problem(nullptr, Every).Contains(TEXT("EntityClassDefinition.synthetic_tool is missing")));
        TestTrue(TEXT("... and says what to run"), NoLift.Problem(nullptr, Every).Contains(TEXT("-run=SCPrepare -Scenario=t")));
        NoLift.TractorRecordJson = R.TractorRecordJson.Replace(TEXT("\"Beam\""), TEXT("\"Other_Beam\""));
        TestTrue(TEXT("a tractor record without the setup's action"), NoLift.Problem(nullptr, Every).Contains(TEXT("synthetic_tool has no")));
    }
    TestFalse(TEXT("a record without a vehicle level does not read"), FUCPrepared::Parse(TEXT("{\"scenario\": \"t\", \"definition\": \"{}\"}"), Back, Error));

    auto All = [](const FString&) { return true; };
    TestEqual(TEXT("prepared and unchanged: runs"), R.Problem(&Source, All), FString());
    TestEqual(TEXT("no definition on disk (a packaged game): runs"), R.Problem(nullptr, All), FString());
    FUCPrepared Old = R;
    Old.Format = FUCPrepared::RecordFormat - 1;
    TestTrue(TEXT("another format is stale"), Old.Problem(&Source, All).Contains(TEXT("format")));
    TestTrue(TEXT("... and says what to run"), Old.Problem(&Source, All).Contains(TEXT("-run=SCPrepare -Scenario=t")));
    TestTrue(TEXT("a missing vehicle level"),
             R.Problem(&Source, [&](const FString& L) { return L != R.VehicleLevel; }).Contains(R.VehicleLevel));
    TestTrue(TEXT("a missing environment level"),
             R.Problem(&Source, [&](const FString& L) { return L != R.EnvironmentLevel; }).Contains(R.EnvironmentLevel));
    TestTrue(TEXT("a missing player body level"), R.Problem(&Source, [&](const FString& L) { return L != R.PlayerLevel; }).Contains(R.PlayerLevel));
    TestTrue(TEXT("missing traversal clips"), R.Problem(&Source, [&](const FString& L) { return L != R.TraversalClips; }).Contains(R.TraversalClips));
    FUCPrepared NoTraversal = R;
    NoTraversal.TraversalClips.Reset();
    TestTrue(TEXT("a record that names no traversal clips"), NoTraversal.Problem(&Source, All).Contains(TEXT("traversal clips")));
    // The clips follow the levels they were read from: a level saved again since (another id in its stamp) makes them stale.
    {
        // A folder of this run's own, removed afterwards with only what it wrote.
        const FString Folder = TEXT("SCTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        const FString Body = TEXT("/Game/") + Folder + TEXT("/Body_ids"), Clips = TEXT("/Game/") + Folder + TEXT("/Traversal_ids");
        const FString BodyStamp = FUCPrepared::StampFile(Body), ClipsStamp = FUCPrepared::StampFile(Clips);
        ON_SCOPE_EXIT
        {
            IFileManager::Get().Delete(*BodyStamp, false, true, true);
            IFileManager::Get().Delete(*ClipsStamp, false, true, true);
            IFileManager::Get().DeleteDirectory(*FPaths::Combine(FPaths::ProjectContentDir(), Folder), false, false); // empty now
        };
        FUCPrepared Ids;
        Ids.PlayerLevel = Body;
        Ids.VehicleLevel = Body; // one stamp stands for both named levels here
        TestEqual(TEXT("no ids, no sources"), Ids.TraversalSources(), FString());
        FFileHelper::SaveStringToFile(FString::Printf(TEXT("%d\nb\n"), FUCPrepared::StampFormat), *BodyStamp);
        TestEqual(TEXT("a level stamped without an id: no sources"), Ids.TraversalSources(), FString());
        FFileHelper::SaveStringToFile(FString::Printf(TEXT("%d\nb\nid-1\n"), FUCPrepared::StampFormat), *BodyStamp);
        TestEqual(TEXT("ids for the named levels, the absent environment empty"), Ids.TraversalSources(), FString(TEXT("id-1|id-1|")));
        FFileHelper::SaveStringToFile(FString::Printf(TEXT("%d\nb\nid-c\n%s\n"), FUCPrepared::StampFormat, *Ids.TraversalSources()), *ClipsStamp);
        TestEqual(TEXT("a level's id"), FUCPrepared::LevelId(Body), FString(TEXT("id-1")));
        TestEqual(TEXT("the clips read from these levels"), FUCPrepared::RecordedSources(Clips), Ids.TraversalSources());
        FFileHelper::SaveStringToFile(FString::Printf(TEXT("%d\nb\nid-2\n"), FUCPrepared::StampFormat), *BodyStamp);
        TestNotEqual(TEXT("... no longer once the body saved again"), FUCPrepared::RecordedSources(Clips), Ids.TraversalSources());
    }
    TestTrue(TEXT("the traversal clips are one asset per level set"),
             R.TraversalClips.StartsWith(TEXT("/Game/SC/Players/Traversal/Traversal_")) &&
                 USCViewerSubsystem::TraversalClipsPath(R.PlayerLevel, R.VehicleLevel, FString()) != R.TraversalClips &&
                 USCViewerSubsystem::TraversalClipsPath(R.PlayerLevel, R.VehicleLevel, R.EnvironmentLevel) == R.TraversalClips);
    FUCPrepared NoPlayer = R;
    NoPlayer.PlayerLevel.Reset();
    TestTrue(TEXT("a record that names no player body level"), NoPlayer.Problem(&Source, All).Contains(TEXT("player body")));
    FUCScenario Changed = Source;
    Changed.Json += TEXT(" ");
    TestTrue(TEXT("a changed definition is stale"), R.Problem(&Changed, All).Contains(TEXT("changed")));
    Changed = Source;
    Changed.Json = Changed.Json.Replace(TEXT("\"T\""), TEXT("\"t\""), ESearchCase::CaseSensitive);
    TestTrue(TEXT("a definition changed only in case is stale"), R.Problem(&Changed, All).Contains(TEXT("changed")));
    // A checkout that turns LF line ends into CRLF (git's autocrlf) changes no definition.
    FUCPrepared Lf = R;
    Lf.Definition = R.Definition.Replace(TEXT(", "), TEXT(",\n")) + TEXT("\n");
    Lf.CargoDefinition = R.CargoDefinition + TEXT("\n");
    Changed = Source;
    Changed.Json = Lf.Definition.Replace(TEXT("\n"), TEXT("\r\n"));
    Changed.CargoJson = Lf.CargoDefinition.Replace(TEXT("\n"), TEXT("\r\n"));
    TestEqual(TEXT("CRLF for LF is no change"), Lf.Problem(&Changed, All), FString());
    Changed = Source;
    Changed.CargoJson.Reset();
    TestTrue(TEXT("a changed cargo setup is stale"), R.Problem(&Changed, All).Contains(TEXT("cargo setup")));
    Changed = Source;
    Changed.CargoJson = Changed.CargoJson.Replace(TEXT("\"c\""), TEXT("\"C\""), ESearchCase::CaseSensitive);
    TestTrue(TEXT("a cargo setup changed only in case is stale"), R.Problem(&Changed, All).Contains(TEXT("cargo setup")));
    // A scenario without an environment (the map's own hangar): no environment entry, no environment level.
    FUCScenario Bare;
    TestTrue(TEXT("a definition without an environment"), FUCScenario::Parse(TEXT("t"), Seated(TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\"}")), FString(), Bare, Error));
    const FUCPrepared NoEnvironment = Complete(Bare, TEXT("t"));
    TestTrue(TEXT("... its record lists none"), NoEnvironment.Environments.IsEmpty() && NoEnvironment.EnvironmentLevel.IsEmpty());
    TestEqual(TEXT("no environment: only the vehicle level is needed"),
              NoEnvironment.Problem(nullptr, [&](const FString& L) {
                  return L == NoEnvironment.VehicleLevel || L == NoEnvironment.PlayerLevel || L == NoEnvironment.TraversalClips;
              }), FString());
    FUCPrepared StrayEnvironment = NoEnvironment;
    StrayEnvironment.EnvironmentLevel = R.EnvironmentLevel;
    Digest(StrayEnvironment);
    TestTrue(TEXT("... an environment level the definition does not name"), !StrayEnvironment.Problem(nullptr, All).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCCargoFxMappingTest, "SCBridge.Scenario.CargoFxMapping",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCCargoFxMappingTest::RunTest(const FString&)
{
    // MaterialEffects.xml's custom effects: an entry per surface group, "default" when the group has none.
    TMap<FString, TMap<FString, FString>> Custom;
    TestTrue(TEXT("custom effects read"), FSCCargoFxMapping::ParseCustomEffects(
        TEXT("<MaterialEffects><CustomEffects><Effect name=\"Ship_Hit\"><SurfaceTypeGroup name=\"Metal\" fx=\"lib:metal_hit\"/>")
        TEXT("<SurfaceTypeGroup name=\"default\" fx=\"lib:any_hit\"/></Effect></CustomEffects></MaterialEffects>"), Custom));
    TestEqual(TEXT("the group's entry"), FSCCargoFxMapping::EntryFor(Custom, TEXT("ship_hit"), TEXT("metal")), FString(TEXT("lib:metal_hit")));
    TestEqual(TEXT("the default entry"), FSCCargoFxMapping::EntryFor(Custom, TEXT("Ship_Hit"), TEXT("glass")), FString(TEXT("lib:any_hit")));
    TestEqual(TEXT("an unknown custom effect"), FSCCargoFxMapping::EntryFor(Custom, TEXT("other"), TEXT("metal")), FString());
    TestFalse(TEXT("no CustomEffects"), FSCCargoFxMapping::ParseCustomEffects(TEXT("<MaterialEffects/>"), Custom));
    // An FXLib entry's first particle and its scale range; a ship record's contact custom effect.
    const FSCCargoFxMapping::FEffect E = FSCCargoFxMapping::ParseEntry(
        TEXT("{\"particles\": [{\"reference\": \"guid|lib/fx.impact\", \"attributes\": {\"minscale\": \"0.5\", \"maxscale\": \"2\"}}]}"));
    TestTrue(TEXT("an entry's particle and scales"), E.Reference == TEXT("guid|lib/fx.impact") && E.MinScale == 0.5f && E.MaxScale == 2.f);
    TestEqual(TEXT("a record's contact custom effect"),
              FSCCargoFxMapping::ContactCustomEffect(TEXT("{\"Components\": [{\"__type\": \"CollisionMFXEntityParams\", \"customEffect\": \"Ship_Hit\"}]}")),
              FString(TEXT("Ship_Hit")));
    // The mapping a record keeps.
    FSCCargoFxMapping M;
    FSCCargoFxMapping::FGroup& Metal = M.Groups.Add(TEXT("metal"));
    Metal.Hit = E;
    Metal.Contacts.Add(TEXT("CRUS_Starlifter_C2"), E);
    Metal.Contacts.Add(TEXT("AsteroidETypeMineableRock"), FSCCargoFxMapping::FEffect());
    M.Groups.Add(TEXT("plastic"));
    FSCCargoFxMapping Back;
    TestTrue(TEXT("the mapping reads"), FSCCargoFxMapping::Parse(M.ToJson(), Back));
    const FSCCargoFxMapping::FGroup* Kept = Back.Groups.Find(TEXT("metal"));
    TestTrue(TEXT("the mapping round-trips"), Back.Groups.Num() == 2 && Kept && Kept->Hit.Reference == E.Reference && Kept->Hit.MaxScale == 2.f &&
                                                 Kept->Contacts.Num() == 2 && Kept->Contacts[TEXT("CRUS_Starlifter_C2")].MinScale == 0.5f &&
                                                 Kept->Contacts[TEXT("AsteroidETypeMineableRock")].Reference.IsEmpty());
    TestTrue(TEXT("... a surface with nothing to play"), Back.Groups.Contains(TEXT("plastic")) && Back.Groups[TEXT("plastic")].Hit.Reference.IsEmpty());
    TestFalse(TEXT("a mapping without surfaces (record format 35) does not read"),
              FSCCargoFxMapping::Parse(TEXT("{\"box_group\": \"metal\", \"hit\": {}, \"contacts\": {}}"), Back));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPreparedLevelsTest, "SCBridge.Scenario.LevelNamesAndPaints",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCPreparedLevelsTest::RunTest(const FString&)
{
    // Where the prep step writes and the game looks (USCViewerSubsystem::EnvironmentLevelPath / ShipLevelPath).
    const FString Level = USCViewerSubsystem::EnvironmentLevelPath(Hangar);
    TestTrue(TEXT("an object container: ") + Level, Level.StartsWith(TEXT("/Game/SC/Hangars/Maps/hightech_a_hangar_xltop_001_")) && Level.Len() == 
             FString(TEXT("/Game/SC/Hangars/Maps/hightech_a_hangar_xltop_001_")).Len() + 8);
    TestEqual(TEXT("... with backslashes"), USCViewerSubsystem::EnvironmentLevelPath(FString(Hangar).Replace(TEXT("/"), TEXT("\\"))), Level);
    TestEqual(TEXT("... in other case (archive paths ignore it)"), USCViewerSubsystem::EnvironmentLevelPath(FString(Hangar).ToUpper()), Level);
    // Containers whose last two parts make the same name are other levels.
    TestNotEqual(TEXT("a_b/c and a/b_c"), USCViewerSubsystem::EnvironmentLevelPath(TEXT("Data/x/a_b/c.socpak")),
                 USCViewerSubsystem::EnvironmentLevelPath(TEXT("Data/x/a/b_c.socpak")));
    TestNotEqual(TEXT("the same last two parts in another tree"), USCViewerSubsystem::EnvironmentLevelPath(TEXT("Data/x/a/b.socpak")),
                 USCViewerSubsystem::EnvironmentLevelPath(TEXT("Data/y/a/b.socpak")));
    TestEqual(TEXT("no object container"), USCViewerSubsystem::EnvironmentLevelPath(TEXT("out/hangars/x")), FString());
    const FString Valley = USCViewerSubsystem::EnvironmentLevelPath(TEXT("valley_load.valley"));
    TestTrue(TEXT("a generated valley: ") + Valley, Valley.StartsWith(TEXT("/Game/SC/Hangars/Maps/valley_load_")) && Valley.Len() == 42);
    // A player body's level: one per body, whatever writes it the same way.
    const FString Body = USCViewerSubsystem::PlayerLevelPath(TEXT("female"), TEXT("Data/Scripts/L.xml"), {TEXT("a"), TEXT("b")}, true);
    TestTrue(TEXT("a player body: ") + Body, Body.StartsWith(TEXT("/Game/SC/Players/Maps/Player_female_")));
    TestEqual(TEXT("... the same body in other case, slashes and weapon order"),
              USCViewerSubsystem::PlayerLevelPath(TEXT("Female"), TEXT("data\\scripts\\l.xml"), {TEXT("B"), TEXT(" a")}, true), Body);
    TestEqual(TEXT("... the loadout without its Data/ prefix (the exporter reads it there)"),
              USCViewerSubsystem::PlayerLevelPath(TEXT("female"), TEXT("Scripts/L.xml"), {TEXT("a"), TEXT("b")}, true), Body);
    TestNotEqual(TEXT("... another loadout"), USCViewerSubsystem::PlayerLevelPath(TEXT("female"), TEXT("Data/Scripts/M.xml"), {TEXT("a"), TEXT("b")}, true), Body);
    TestNotEqual(TEXT("... other weapons"), USCViewerSubsystem::PlayerLevelPath(TEXT("female"), TEXT("Data/Scripts/L.xml"), {TEXT("a")}, true), Body);
    TestNotEqual(TEXT("... without spares"), USCViewerSubsystem::PlayerLevelPath(TEXT("female"), TEXT("Data/Scripts/L.xml"), {TEXT("a"), TEXT("b")}, false), Body);
    TestEqual(TEXT("... no gender: the one the export asks for"), USCViewerSubsystem::PlayerLevelPath(FString(), FString(), {}, true),
              USCViewerSubsystem::PlayerLevelPath(ISCArchive::DefaultPlayerGender, FString(), {}, true));
    TestEqual(TEXT("... a weapon named twice"), USCViewerSubsystem::PlayerLevelPath(TEXT("female"), TEXT("Data/Scripts/L.xml"), {TEXT("a"), TEXT("b"), TEXT("A")}, true), Body);
    TestEqual(TEXT("a ship"), USCViewerSubsystem::ShipLevelPath(TEXT("CRUS_Starlifter_C2")), FString(TEXT("/Game/SC/Ships/Maps/CRUS_Starlifter_C2")));
    TestEqual(TEXT("a ship with a paint"), USCViewerSubsystem::ShipLevelPath(TEXT("CRUS_Starlifter_C2"), TEXT("crus.starlifter-pirate")),
              FString(TEXT("/Game/SC/Ships/Maps/CRUS_Starlifter_C2__crus_starlifter_pirate")));

    // "__" marks a paint variant only: an entity's own part never holds it (the Garage lists entities from level names).
    TestFalse(TEXT("an entity's own level"), USCViewerSubsystem::IsShipPaintLevel(USCViewerSubsystem::ShipLevelPath(TEXT("CRUS_Starlifter_C2"))));
    TestTrue(TEXT("a paint level"), USCViewerSubsystem::IsShipPaintLevel(USCViewerSubsystem::ShipLevelPath(TEXT("CRUS_Starlifter_C2"), TEXT("pirate_1234abcd"))));
    TestFalse(TEXT("an entity name with a double underscore is no paint level"), USCViewerSubsystem::IsShipPaintLevel(USCViewerSubsystem::ShipLevelPath(TEXT("A__B"))));
    TArray<FSCPaintVariant> Paints;
    Paints.AddDefaulted(2);
    Paints[0].DisplayName = TEXT("Starlifter Pirate");
    Paints[0].PaletteId = TEXT("crus_starlifter_pirate");
    Paints[1].DisplayName = TEXT("Starlifter Ghoulish Green");
    Paints[1].PaletteId = TEXT("crus_starlifter_ghoul");
    int32 Index = 7;
    TestTrue(TEXT("default"), USCViewerSubsystem::ResolvePaint(Paints, TEXT("default"), Index) && Index == INDEX_NONE);
    TestTrue(TEXT("empty is the default"), USCViewerSubsystem::ResolvePaint(Paints, TEXT(""), Index) && Index == INDEX_NONE);
    TestTrue(TEXT("an index"), USCViewerSubsystem::ResolvePaint(Paints, TEXT("1"), Index) && Index == 1);
    TestTrue(TEXT("a part of the name"), USCViewerSubsystem::ResolvePaint(Paints, TEXT("Ghoulish"), Index) && Index == 1);
    TestTrue(TEXT("a part of the palette id"), USCViewerSubsystem::ResolvePaint(Paints, TEXT("pirate"), Index) && Index == 0);
    TestFalse(TEXT("an index past the paints"), USCViewerSubsystem::ResolvePaint(Paints, TEXT("2"), Index));
    TestFalse(TEXT("a name of none"), USCViewerSubsystem::ResolvePaint(Paints, TEXT("Wikelo"), Index));
    return true;
}

// GAME-1: a scenario belongs to the world it started in. A world change while it loads, starts or runs fails it with
// that reason (not with whichever check trips first on the new world's empty scene), and the cargo setup is not handed to
// the next world.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCScenarioWorldTest, "SCBridge.Scenario.WorldChange",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCScenarioWorldTest::RunTest(const FString&)
{
    using S = UUCScenarioSubsystem;
    using EStep = S::EWorldStep;
    UWorld* A = UWorld::CreateWorld(EWorldType::Game, false);
    UWorld* B = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT
    {
        A->DestroyWorld(false);
        B->DestroyWorld(false);
    };
    // The rule.
    for (const S::EState Active : {S::EState::Loading, S::EState::Starting, S::EState::Running})
    {
        const FString In = FString(TEXT(" (")) + S::StateName(Active) + TEXT(")");
        TestTrue(TEXT("no world yet: wait") + In, S::WorldStep(Active, false, false, nullptr, nullptr, false) == EStep::Wait);
        TestTrue(TEXT("a world that does not play yet (the engine's placeholder): wait") + In, S::WorldStep(Active, false, false, nullptr, A, false) == EStep::Wait);
        TestTrue(TEXT("the first world that plays is the run's") + In, S::WorldStep(Active, false, false, nullptr, A, true) == EStep::Bind);
        TestTrue(TEXT("the same world: keep") + In, S::WorldStep(Active, true, false, A, A, true) == EStep::Keep);
        TestTrue(TEXT("another world: lost") + In, S::WorldStep(Active, true, false, A, B, true) == EStep::Lost);
        TestTrue(TEXT("its world cleaned up and replaced at the same address: lost") + In, S::WorldStep(Active, true, true, A, A, true) == EStep::Lost);
        TestTrue(TEXT("its world gone (the weak pointer reads null): lost") + In, S::WorldStep(Active, true, false, nullptr, B, true) == EStep::Lost);
    }
    for (const S::EState Idle : {S::EState::None, S::EState::Refused, S::EState::Failed})
        TestTrue(FString(TEXT("nothing of a run to lose in state ")) + S::StateName(Idle), S::WorldStep(Idle, true, true, A, B, true) == EStep::Keep);

    // The subsystem: its world's cleanup takes the cargo setup away at once, and the next tick fails the run with the reason.
    AddExpectedError(TEXT("SCENARIO_FAILED id= the world changed while the scenario ran"), EAutomationExpectedErrorFlags::Contains, 3);
    UUCSettings* Settings = UUCSettings::Get();
    const FString SavedJson = Settings->ScenarioCargoJson, SavedProblem = Settings->ScenarioCargoProblem;
    const TMap<FString, FString> SavedLevels = Settings->ScenarioCargoLevels;
    ON_SCOPE_EXIT
    {
        Settings->ScenarioCargoJson = SavedJson;
        Settings->ScenarioCargoLevels = SavedLevels;
        Settings->ScenarioCargoProblem = SavedProblem;
    };
    S* Scenario = NewObject<S>(NewObject<UGameInstance>(GEngine)); // not initialized: no ticker, no viewer
    Scenario->State = S::EState::Starting;
    TestFalse(TEXT("a world that has not begun play is not the run's"), Scenario->StepWorld(A));
    TestFalse(TEXT("... not bound"), Scenario->bRunWorldBound);
    Scenario->RunWorld = A; // as StepWorld binds a world that plays
    Scenario->bRunWorldBound = true;
    TestTrue(TEXT("its own world: the tick goes on"), Scenario->StepWorld(A));
    Settings->ScenarioCargoJson = TEXT("{\"synthetic\": true}");
    Settings->ScenarioCargoLevels = {{TEXT("Box"), TEXT("/Game/Synthetic/Box")}};
    Scenario->OnWorldCleanup(B, true, true);
    TestTrue(TEXT("another world's cleanup changes nothing"), !Scenario->bRunWorldLost && !Settings->ScenarioCargoJson.IsEmpty());
    Scenario->OnWorldCleanup(A, true, true);
    TestTrue(TEXT("its world's cleanup is noted"), Scenario->bRunWorldLost);
    TestTrue(TEXT("... and the cargo setup is not left for the next world"), Settings->ScenarioCargoJson.IsEmpty() && Settings->ScenarioCargoLevels.IsEmpty());
    TestTrue(TEXT("the run is still starting until its next tick"), Scenario->GetState() == S::EState::Starting);
    TestFalse(TEXT("the next tick ends there"), Scenario->StepWorld(B));
    TestTrue(TEXT("the run failed"), Scenario->GetState() == S::EState::Failed);
    TestEqual(TEXT("with what happened"), Scenario->GetProblem(), FString(TEXT("the world changed while the scenario ran")));
    TestTrue(TEXT("a failed run has no world to lose"), Scenario->StepWorld(B));

    // Two runs share the setup on the settings' class default object (two PIE clients, cross-review round 2): one run's
    // world going, and its failure, leave it to the other; that run's next world is not handed it.
    S* First = NewObject<S>(NewObject<UGameInstance>(GEngine));
    S* Other = NewObject<S>(NewObject<UGameInstance>(GEngine));
    First->State = Other->State = S::EState::Loading;
    First->RunWorld = A;
    First->bRunWorldBound = true;
    Settings->ScenarioCargoJson = TEXT("{\"synthetic\": true}");
    Settings->ScenarioCargoLevels = {{TEXT("Box"), TEXT("/Game/Synthetic/Box")}};
    First->HoldCargoSetupForTest();
    Other->HoldCargoSetupForTest();
    ON_SCOPE_EXIT
    {
        First->ReleaseCargoSetup();
        Other->ReleaseCargoSetup();
    };
    TestTrue(TEXT("a run's own world is handed its setup"), First->HandsCargoSetupTo(A));
    TestFalse(TEXT("... another world is not"), First->HandsCargoSetupTo(B));
    First->OnWorldCleanup(A, true, true);
    TestTrue(TEXT("one run's world going leaves the setup to the other run"),
             !Settings->ScenarioCargoJson.IsEmpty() && Settings->ScenarioCargoLevels.Contains(TEXT("Box")));
    TestFalse(TEXT("... the lost run's next world is not handed it"), First->HandsCargoSetupTo(B) || First->ClaimCargoSetup(B, true) != S::ECargoHandoff::Refused);
    TestTrue(TEXT("... the other run still is"), Other->ClaimCargoSetup(B, true) == S::ECargoHandoff::Handed && Other->HandsCargoSetupTo(B));
    TestFalse(TEXT("the lost run fails on its next tick"), First->StepWorld(B));
    TestTrue(TEXT("... and its failure leaves the setup to the other run too"),
             First->GetState() == S::EState::Failed && !Settings->ScenarioCargoJson.IsEmpty() && Settings->ScenarioCargoLevels.Contains(TEXT("Box")));
    TestTrue(TEXT("the last run to let go clears it"), Other->ReleaseCargoSetup() && Settings->ScenarioCargoJson.IsEmpty() && Settings->ScenarioCargoLevels.IsEmpty());

    // The cargo asks for the setup before the run's first tick (cross-review round 3): the run binds the world then, so a
    // cleanup right after that first handoff is the run's, and the game instance's next world is refused the setup.
    S* Early = NewObject<S>(NewObject<UGameInstance>(GEngine));
    Early->State = S::EState::Loading;
    Early->HoldCargoSetupForTest();
    ON_SCOPE_EXIT { Early->ReleaseCargoSetup(); };
    TestTrue(TEXT("a world that does not play yet is not handed the setup, nor bound"),
             Early->ClaimCargoSetup(A, false) == S::ECargoHandoff::NotYet && !Early->bRunWorldBound);
    TestTrue(TEXT("the first world that plays is handed it, and bound"), Early->ClaimCargoSetup(A, true) == S::ECargoHandoff::Handed &&
                                                                             Early->bRunWorldBound && Early->RunWorld.Get() == A);
    Early->OnWorldCleanup(A, true, true); // no scenario tick in between
    TestTrue(TEXT("its cleanup right after the handoff is the run's"), Early->bRunWorldLost);
    TestTrue(TEXT("... the next world is refused the setup"), Early->ClaimCargoSetup(B, true) == S::ECargoHandoff::Refused);
    TestFalse(TEXT("... and the run's first tick fails it"), Early->StepWorld(B));
    TestEqual(TEXT("... with what happened"), Early->GetProblem(), FString(TEXT("the world changed while the scenario ran")));
    // A run that already ended keeps its state through a cleanup.
    S* Refused = NewObject<S>(NewObject<UGameInstance>(GEngine));
    Refused->State = S::EState::Refused;
    Refused->RunWorld = A;
    Refused->bRunWorldBound = true;
    Refused->OnWorldCleanup(A, true, true);
    TestTrue(TEXT("a refused run is not failed by a world change"), !Refused->bRunWorldLost && Refused->StepWorld(B) && Refused->GetState() == S::EState::Refused);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCScenarioSwitchesTest, "SCBridge.Scenario.ConflictingSwitches",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCScenarioSwitchesTest::RunTest(const FString&)
{
    using S = UUCScenarioSubsystem;
    TestEqual(TEXT("a scenario alone"), S::ConflictingSwitch(TEXT("-Scenario=golem_showcase -SCShowcase -SCMaxQuality")), FString());
    TestEqual(TEXT("-SCLoad"), S::ConflictingSwitch(TEXT("-Scenario=x -SCLoad=DRAK_Golem")), FString(TEXT("-SCLoad")));
    TestEqual(TEXT("-SCEnvironment"), S::ConflictingSwitch(TEXT("-Scenario=x -SCEnvironment=a.socpak")), FString(TEXT("-SCEnvironment")));
    TestEqual(TEXT("-SCPackage"), S::ConflictingSwitch(TEXT("-Scenario=x -SCPackage=out/p")), FString(TEXT("-SCPackage")));
    TestEqual(TEXT("-SCCargoScenario"), S::ConflictingSwitch(TEXT("-Scenario=x -SCCargoScenario=c2_hangar")), FString(TEXT("-SCCargoScenario")));
    TestEqual(TEXT("-SCPlayerDemo=<entity> loads a vehicle"), S::ConflictingSwitch(TEXT("-Scenario=x -SCPlayerDemo=DRAK_Golem")), FString(TEXT("-SCPlayerDemo")));
    TestEqual(TEXT("-SCPlayerDemo alone loads none"), S::ConflictingSwitch(TEXT("-Scenario=x -SCPlayerDemo")), FString());
    TestEqual(TEXT("-SCNoCooked"), S::ConflictingSwitch(TEXT("-Scenario=x -SCNoCooked")), FString(TEXT("-SCNoCooked")));
    TestEqual(TEXT("-SCPlayerLoadout: the body is the scenario's"), S::ConflictingSwitch(TEXT("-Scenario=x -SCPlayerLoadout=Data/L.xml")), FString(TEXT("-SCPlayerLoadout")));
    TestEqual(TEXT("-SCPlayerWeapons"), S::ConflictingSwitch(TEXT("-Scenario=x -SCPlayerWeapons=a,b")), FString(TEXT("-SCPlayerWeapons")));
    TestEqual(TEXT("-SCPlayerPackage"), S::ConflictingSwitch(TEXT("-Scenario=x -SCPlayerPackage=kit.tar")), FString(TEXT("-SCPlayerPackage")));
    // WP-F10: the record a run reads and the record-only path (editor builds; a packaged game is always record-only).
    TestEqual(TEXT("the published record by default"), S::RecordPath(TEXT("-Scenario=x"), TEXT("x")), FUCPrepared::File(TEXT("x")));
#if WITH_EDITOR
    TestEqual(TEXT("-ScenarioRecord names another (a candidate)"), S::RecordPath(TEXT("-Scenario=x -ScenarioRecord=C:/r/x.json.candidate"), TEXT("x")),
              FString(TEXT("C:/r/x.json.candidate")));
    TestTrue(TEXT("-ScenarioRecordOnly takes the cooked path"), S::RecordOnly(TEXT("-Scenario=x -ScenarioRecordOnly")));
#endif
    TestEqual(TEXT("... not without it"), S::RecordOnly(TEXT("-Scenario=x")), FPlatformProperties::RequiresCookedData());
    TestEqual(TEXT("-SCNoArchive is no conflicting switch"), S::ConflictingSwitch(TEXT("-Scenario=x -SCNoArchive -ScenarioRecordOnly")), FString());
    // Automation that puts the camera: the scenario leaves the camera and the start to it.
    TestFalse(TEXT("a scenario alone puts its camera"), S::AutomationOwnsCamera(TEXT("-Scenario=x -SCShowcase")));
    TestTrue(TEXT("-SCCamera"), S::AutomationOwnsCamera(TEXT("-Scenario=x -SCCamera=orbit")));
    TestTrue(TEXT("-SCScript"), S::AutomationOwnsCamera(TEXT("-Scenario=x -SCScript=route.txt")));
    TestTrue(TEXT("-SCPlayerDemo"), S::AutomationOwnsCamera(TEXT("-Scenario=x -SCPlayerDemo")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCScenarioV2Test, "SCBridge.Scenario.DefinitionV2",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCScenarioV2Test::RunTest(const FString&)
{
    // WP-F10 §2: environments, start_environment, world, placements.
    FUCScenario S;
    FString Error;
    const FString Full = Placements(FString::Join(TArray<FString>{PilotC2, SecondC2, GolemC}, TEXT(", ")));
    TestTrue(TEXT("a v2 definition reads: ") + Error, FUCScenario::Parse(TEXT("t"), V2(Full + TEXT(", \"player\": {\"start\": \"Pilot\"}, \"unknown_top\": 1")), FString(), S, Error));
    TestEqual(TEXT("... its environments"), FString::Join(S.Environments, TEXT("|")), FString::Join(TArray<FString>{EnvA, EnvB, EnvC}, TEXT("|")));
    TestEqual(TEXT("... the start environment"), S.StartEnvironment, 1);
    TestEqual(TEXT("... Environment is the start one"), S.Environment, FString(EnvB));
    TestEqual(TEXT("... player.start unchanged"), S.Start, FString(TEXT("Pilot")));
    TestEqual(TEXT("... the world"), S.World, FString(TEXT("World/test-route.json")));
    TestEqual(TEXT("... three placements"), S.Placements.Num(), 3);
    TestTrue(TEXT("... the pilot's"), S.PilotPlacement() == 0 && S.Placements[0].bPilot && !S.Placements[1].bPilot);
    // Two placements spelled differently, one of them the pilot's: one vehicle class.
    TestEqual(TEXT("... one vehicle entry per class, the scenario's first"), FString::Join(S.VehicleClasses(), TEXT(",")),
              FString(TEXT("CRUS_Starlifter_C2,DRAK_Golem")));
    TestTrue(TEXT("... against its route"), S.CheckWorld(Route(), Error));
    TestTrue(TEXT("start_environment defaults to 0"),
             FUCScenario::Parse(TEXT("t"), Seated(FString::Printf(TEXT("{\"vehicle\": \"V\", \"environments\": [\"%s\", \"%s\"]}"), EnvA, EnvB)), FString(), S, Error) &&
                 S.StartEnvironment == 0 && S.Environment == EnvA);
    TestTrue(TEXT("\"environment\" is a one-item list"),
             FUCScenario::Parse(TEXT("t"), Definition(FString()), FString(), S, Error) && S.Environments.Num() == 1 && S.Environments[0] == Hangar);
    TestTrue(TEXT("neither: none"), FUCScenario::Parse(TEXT("t"), Seated(TEXT("{\"vehicle\": \"V\"}")), FString(), S, Error) && S.Environments.IsEmpty() && S.Environment.IsEmpty());

    auto Refused = [&](const TCHAR* What, const FString& Json, const FString& CargoJson = FString()) {
        FUCScenario Out;
        FString Why;
        const bool bRead = FUCScenario::Parse(TEXT("t"), Json, CargoJson, Out, Why);
        TestFalse(FString(What) + TEXT(" is refused"), bRead);
        if (!bRead) AddInfo(FString(What) + TEXT(": ") + Why);
    };
    Refused(TEXT("environments with environment"),
            FString::Printf(TEXT("{\"vehicle\": \"V\", \"environment\": \"%s\", \"environments\": [\"%s\"]}"), EnvA, EnvB));
    Refused(TEXT("environments twice"), V2(FString(), FString::Printf(TEXT("\"%s\", \"%s\", \"%s\""), EnvA, EnvB, EnvA)));
    Refused(TEXT("environments twice, by same_container (case, Data/, backslashes)"),
            V2(FString(), FString::Printf(TEXT("\"%s\", \"%s\", \"objectcontainers\\\\t\\\\a\\\\ENV_A.socpak\""), EnvA, EnvB)));
    Refused(TEXT("environments that are no list"), FString::Printf(TEXT("{\"vehicle\": \"V\", \"environments\": \"%s\"}"), EnvA));
    TestTrue(TEXT("an empty environments list: none, as neither field"),
             FUCScenario::Parse(TEXT("t"), Seated(TEXT("{\"vehicle\": \"V\", \"environments\": []}")), FString(), S, Error) && S.Environments.IsEmpty() &&
                 S.Environment.IsEmpty());
    Refused(TEXT("start_environment with an empty environments list"), TEXT("{\"vehicle\": \"V\", \"environments\": [], \"start_environment\": 0}"));
    Refused(TEXT("an environment that is no object container"), TEXT("{\"vehicle\": \"V\", \"environments\": [\"out/hangars/x\"]}"));
    Refused(TEXT("an environment that is no string"), TEXT("{\"vehicle\": \"V\", \"environments\": [3]}"));
    // The singular string fields typed as written: an object, a list, a number or a boolean is refused, never read as
    // empty (no environment) or converted.
    for (const TCHAR* Field : {TEXT("environment"), TEXT("vehicle"), TEXT("skin"), TEXT("name"), TEXT("cargo"), TEXT("music")})
        for (const TCHAR* Value : {TEXT("{\"path\": \"Data/ObjectContainers/x.socpak\"}"), TEXT("[\"Data/ObjectContainers/x.socpak\"]"), TEXT("3"), TEXT("true")})
            Refused(*FString::Printf(TEXT("\"%s\": %s"), Field, Value),
                    FCString::Strcmp(Field, TEXT("vehicle")) == 0 ? FString::Printf(TEXT("{\"vehicle\": %s}"), Value)
                                                                  : FString::Printf(TEXT("{\"vehicle\": \"V\", \"%s\": %s}"), Field, Value));
    Refused(TEXT("start_environment out of range"),
            FString::Printf(TEXT("{\"vehicle\": \"V\", \"environments\": [\"%s\", \"%s\"], \"start_environment\": 2}"), EnvA, EnvB));
    Refused(TEXT("start_environment without environments"), TEXT("{\"vehicle\": \"V\", \"start_environment\": 0}"));
    Refused(TEXT("start_environment negative"), FString::Printf(TEXT("{\"vehicle\": \"V\", \"environments\": [\"%s\"], \"start_environment\": -1}"), EnvA));
    Refused(TEXT("start_environment fractional"), FString::Printf(TEXT("{\"vehicle\": \"V\", \"environments\": [\"%s\"], \"start_environment\": 0.5}"), EnvA));
    Refused(TEXT("start_environment a string"), FString::Printf(TEXT("{\"vehicle\": \"V\", \"environments\": [\"%s\"], \"start_environment\": \"0\"}"), EnvA));
    Refused(TEXT("world that is no string"), FString::Printf(TEXT("{\"vehicle\": \"V\", \"environments\": [\"%s\"], \"world\": 1}"), EnvA));
    Refused(TEXT("world outside Config"), FString::Printf(TEXT("{\"vehicle\": \"V\", \"environments\": [\"%s\"], \"world\": \"../x.json\"}"), EnvA));
    Refused(TEXT("placements without world"),
            FString::Printf(TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"environments\": [\"%s\"], \"placements\": [%s]}"), EnvB, PilotC2));
    Refused(TEXT("placements that are no list"), V2(TEXT(", \"placements\": {}")));
    Refused(TEXT("an unknown key in a placement"),
            V2(Placements(TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"landing_area\": \"bbbb-1\", \"pilot\": true, \"pose\": [0, 0, 0]}"))));
    Refused(TEXT("a placement's pilot that is no boolean"),
            V2(Placements(TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"landing_area\": \"bbbb-1\", \"pilot\": \"yes\"}"))));
    Refused(TEXT("a placement's vehicle that is no string"), V2(Placements(FString(PilotC2) + TEXT(", {\"vehicle\": 3, \"landing_area\": \"aaaa-1\"}"))));
    Refused(TEXT("a placement without a landing area"), V2(Placements(FString(PilotC2) + TEXT(", {\"vehicle\": \"DRAK_Golem\"}"))));
    Refused(TEXT("a landing area twice"), V2(Placements(FString(PilotC2) + TEXT(", {\"vehicle\": \"DRAK_Golem\", \"landing_area\": \"BBBB-1\"}"))));
    Refused(TEXT("no pilot"), V2(Placements(FString(SecondC2) + TEXT(", ") + GolemC)));
    Refused(TEXT("two pilots"), V2(Placements(FString(PilotC2) + TEXT(", {\"vehicle\": \"crus_starlifter_c2\", \"landing_area\": \"aaaa-1\", \"pilot\": true}"))));
    Refused(TEXT("no placement (an empty list has no pilot)"), V2(Placements(FString())));
    Refused(TEXT("a pilot that is not the scenario's vehicle"), V2(Placements(TEXT("{\"vehicle\": \"DRAK_Golem\", \"landing_area\": \"bbbb-1\", \"pilot\": true}"))));
    // The cargo setup goes with the loaded (start) environment.
    const FString WithCargo = V2(TEXT(", \"cargo\": \"c\"") + Full);
    TestTrue(TEXT("a cargo setup for the start environment"), FUCScenario::Parse(TEXT("t"), WithCargo, Cargo(TEXT("CRUS_Starlifter_C2"), EnvB), S, Error));
    Refused(TEXT("a cargo setup for a listed but unloaded environment"), WithCargo, Cargo(TEXT("CRUS_Starlifter_C2"), EnvA));

    // Against the route (CheckWorld; FUCScenario::Load runs it with the route file).
    auto WorldRefused = [&](const TCHAR* What, const FString& Json, const FString& RouteJson) {
        FUCScenario Out;
        FString Why;
        if (!TestTrue(FString(What) + TEXT(": the definition reads: ") + Why, FUCScenario::Parse(TEXT("t"), Json, FString(), Out, Why))) return;
        const bool bOk = Out.CheckWorld(RouteJson, Why);
        TestFalse(FString(What) + TEXT(" is refused"), bOk);
        if (!bOk) AddInfo(FString(What) + TEXT(": ") + Why);
    };
    TestTrue(TEXT("equivalent spellings of the environments (case, no Data/, backslashes) bind the route's"),
             FUCScenario::Parse(TEXT("t"), V2(Full, TEXT("\"objectcontainers/T/A/env_a.socpak\", \"Data\\\\ObjectContainers\\\\t\\\\b\\\\ENV_B.socpak\", ")
                                                   TEXT("\"data/objectcontainers/t/c/env_c.SOCPAK\"")), FString(), S, Error) &&
                 S.CheckWorld(Route(), Error));
    WorldRefused(TEXT("a placement whose landing area is not the route's"), V2(Placements(FString(PilotC2) + TEXT(", {\"vehicle\": \"DRAK_Golem\", \"landing_area\": \"zzzz-1\"}"))),
                 Route());
    WorldRefused(TEXT("a placement whose landing area's environment is not listed"),
                 V2(Placements(FString(PilotC2) + TEXT(", {\"vehicle\": \"DRAK_Golem\", \"landing_area\": \"xxxx-1\"}"))), Route());
    WorldRefused(TEXT("a pilot not in the start environment"),
                 V2(Placements(TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"landing_area\": \"aaaa-1\", \"pilot\": true}"))), Route());
    WorldRefused(TEXT("a route frame binding an unlisted environment"), V2(Placements(PilotC2), FString::Printf(TEXT("\"%s\", \"%s\""), EnvA, EnvB)), Route());
    WorldRefused(TEXT("a listed environment no route frame binds"),
                 V2(Placements(PilotC2), FString::Printf(TEXT("\"%s\", \"%s\", \"%s\", \"Data/ObjectContainers/t/d/env_d.socpak\""), EnvA, EnvB, EnvC)), Route());
    WorldRefused(TEXT("a landing area the route has twice"), V2(Placements(PilotC2)),
                 Route().Replace(TEXT("\"guid\": \"aaaa-1\""), TEXT("\"guid\": \"bbbb-1\"")));
    TestTrue(TEXT("... the same with the frame bound"),
             FUCScenario::Parse(TEXT("t"), V2(Placements(PilotC2), FString::Printf(TEXT("\"%s\", \"%s\", \"%s\", \"Data/ObjectContainers/t/d/env_d.socpak\""), EnvA, EnvB, EnvC)),
                                FString(), S, Error) &&
                 S.CheckWorld(Route(TEXT(", {\"environment\": \"Data/ObjectContainers/t/d/env_d.socpak\"}")), Error));

    // The brief's example (§2, without terrain_mesh: PR 2) against the project's phase 1 route.
    FString PhaseRoute;
    if (TestTrue(TEXT("the phase 1 route reads"), FFileHelper::LoadFileToString(PhaseRoute, *FUCScenario::WorldFile(TEXT("World/phase1-route.json")))))
    {
        const FString Example = TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"environments\": [")
            TEXT("\"Data/ObjectContainers/PU/loc/mod/stanton/station/ser/reststop_ext/rs_ext_hur-l1.socpak\", ")
            TEXT("\"Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_xltop_001_lorville.socpak\", ")
            TEXT("\"Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_lrgfrnt_001_rest_occu.socpak\"], ")
            TEXT("\"start_environment\": 2, \"world\": \"World/phase1-route.json\", \"placements\": [")
            TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"landing_area\": \"4cb68bf3-6880-25e8-97ab-1cdc2d3404bf\", \"pilot\": true}, ")
            TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"landing_area\": \"49ea16e7-82ef-cbb7-ef8d-e8e70507e488\"}, ")
            TEXT("{\"vehicle\": \"DRAK_Golem\", \"landing_area\": \"46d590e9-f0bf-7437-7d9d-5db8525235b6\"}]}");
        TestTrue(TEXT("the brief's example reads: ") + Error, FUCScenario::Parse(TEXT("phase1_route"), Seated(Example), FString(), S, Error));
        TestTrue(TEXT("... and holds against the phase 1 route: ") + Error, S.CheckWorld(PhaseRoute, Error));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPrepared35Test, "SCBridge.Scenario.Format35Record",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCPrepared35Test::RunTest(const FString&)
{
    // WP-F10 §3/§4: the format-35 record and the shallow check. Source is null throughout: the check reads no Config file.
    FUCScenario S;
    FString Error;
    const FString Full = Placements(FString::Join(TArray<FString>{PilotC2, SecondC2, GolemC}, TEXT(", ")));
    if (!TestTrue(TEXT("the definition: ") + Error, FUCScenario::Parse(TEXT("v2"), V2(Full + TEXT(", \"skin\": \"Pirate\"")), FString(), S, Error))) return false;
    const TMap<FString, int32> Areas = {{TEXT("aaaa-1"), 0}, {TEXT("bbbb-1"), 1}, {TEXT("cccc-1"), 2}};
    const FUCPrepared R = Complete(S, TEXT("v2"), Areas);
    auto All = [](const FString&) { return true; };
    TestEqual(TEXT("a complete record runs"), R.Problem(nullptr, All), FString());
    TestTrue(TEXT("... two vehicle entries, the pilot's class first with its paint key"),
             R.Vehicles.Num() == 2 && R.Vehicles[0].Record == TEXT("CRUS_Starlifter_C2") && !R.Vehicles[0].PaintKey.IsEmpty() && R.Vehicles[1].PaintKey.IsEmpty());
    TestEqual(TEXT("... every level named once"), R.NamedLevels().Num(), 3 + 2 + 1); // environments, vehicles, the player body

    // Round trip.
    FUCPrepared Back;
    TestTrue(TEXT("the record round-trips: ") + Error, FUCPrepared::Parse(R.ToJson(), Back, Error));
    TestEqual(TEXT("... as written"), Back.ToJson(), R.ToJson());
    TestTrue(TEXT("... its environments"), Back.Environments.Num() == 3 && Back.Environments[2].Source == EnvC && Back.Environments[2].Level == R.Environments[2].Level &&
                                                Back.Environments[2].Pack == TEXT("SCPacks/v2/env-2.ucpack") && Back.Environments[2].PackDigest == R.Environments[2].PackDigest &&
                                                Back.Environments[2].TranslationCm.Equals(FVector(12.5, -3.0, 0.5), 0.0) && Back.Environments[0].Rigs == TEXT("open") &&
                                                Back.Environments[0].ShipBay == TEXT("ShipBay_01"));
    TestTrue(TEXT("... its vehicles"), Back.Vehicles.Num() == 2 && Back.Vehicles[0].PaintKey == R.Vehicles[0].PaintKey && Back.Vehicles[1].Level == R.Vehicles[1].Level &&
                                           Back.Vehicles[1].Pack == TEXT("SCPacks/v2/vehicle-1.ucpack"));
    TestTrue(TEXT("... its world and bundle"), Back.World && Back.World->Route == TEXT("World/test-route.json") && Back.World->Pack == TEXT("SCPacks/v2/world.ucpack") &&
                                                   Back.World->RouteDigest == R.World->RouteDigest && Back.Bundle && Back.Bundle->Pack == TEXT("SCPacks/v2/bundle.ucpack") &&
                                                   Back.Bundle->Inputs == R.Bundle->Inputs && Back.Bundle->Inputs.Num() == 1 + 3 + 2 + 1);
    // WP-F8 §3.5: the actor pack, the bundle's last input after the world, the environments and the vehicles.
    TestTrue(TEXT("... its actor pack, the bundle's last input"), Back.Actor && Back.Actor->Pack == TEXT("SCPacks/v2/actor.ucpack") &&
                                                                    Back.Actor->PackDigest == R.Actor->PackDigest && Back.Bundle->Inputs.Last() == R.Actor->PackDigest &&
                                                                    Back.Bundle->Inputs[0] == R.World->PackDigest &&
                                                                    Back.Bundle->Inputs[1 + 3 + 1] == R.Vehicles[1].PackDigest);
    TestTrue(TEXT("... its placements"), Back.Placements.Num() == 3 && Back.Placements[2].Id == 2 && Back.Placements[2].VehicleIndex == 1 &&
                                             Back.Placements[2].EnvironmentIndex == 2 && Back.Placements[2].Pad == R.Placements[2].Pad &&
                                             Back.Placements[0].bPilot && !Back.Placements[1].bPilot && Back.Placements[1].Environment == EnvA);
    TestTrue(TEXT("... its level digests and provenance"), Back.LevelDigests.OrderIndependentCompareEqual(R.LevelDigests) && Back.ProvenanceArchive == TEXT("build") &&
                                                               Back.ProvenanceWriter == R.ProvenanceWriter && Back.ProvenanceStampFormat == FUCPrepared::StampFormat);
    TestEqual(TEXT("... it still runs"), Back.Problem(nullptr, All), FString());
    // The record's text edited through its JSON objects.
    auto Edited = [&R](TFunctionRef<void(FJsonObject&)> Edit) {
        TSharedPtr<FJsonObject> Root;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(R.ToJson()), Root);
        Edit(*Root);
        FString Out;
        FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Out));
        return Out;
    };
    TestTrue(TEXT("the record as edited through its JSON objects reads"), FUCPrepared::Parse(Edited([](FJsonObject&) {}), Back, Error));
    TestFalse(TEXT("a placement whose index is no whole number does not read"), FUCPrepared::Parse(Edited([](FJsonObject& O) {
        O.GetArrayField(TEXT("placements"))[2]->AsObject()->SetNumberField(TEXT("vehicle_index"), 1.5);
    }), Back, Error));
    TestFalse(TEXT("a negative index does not read"), FUCPrepared::Parse(Edited([](FJsonObject& O) {
        O.GetArrayField(TEXT("placements"))[2]->AsObject()->SetNumberField(TEXT("environment_index"), -1);
    }), Back, Error));
    TestFalse(TEXT("an environment entry without its presentation does not read"), FUCPrepared::Parse(Edited([](FJsonObject& O) {
        O.GetArrayField(TEXT("environments"))[0]->AsObject()->RemoveField(TEXT("presentation"));
    }), Back, Error));
    TestFalse(TEXT("a vehicle entry without its paint key does not read"), FUCPrepared::Parse(Edited([](FJsonObject& O) {
        O.GetArrayField(TEXT("vehicles"))[0]->AsObject()->RemoveField(TEXT("paint_key"));
    }), Back, Error));
    TestTrue(TEXT("a null world, actor and bundle read as none"), FUCPrepared::Parse(Edited([](FJsonObject& O) {
        O.SetField(TEXT("world"), MakeShared<FJsonValueNull>());
        O.SetField(TEXT("actor"), MakeShared<FJsonValueNull>());
        O.SetField(TEXT("bundle"), MakeShared<FJsonValueNull>());
    }), Back, Error) && !Back.World && !Back.Actor && !Back.Bundle);
    TestTrue(TEXT("a record without an actor pack (from before WP-F8) reads, without one"), FUCPrepared::Parse(Edited([](FJsonObject& O) {
        O.RemoveField(TEXT("actor"));
    }), Back, Error) && !Back.Actor && Back.Bundle);
    TestTrue(TEXT("... and does not run"), Back.Problem(nullptr, All).Contains(TEXT("no actor pack")));
    TestFalse(TEXT("an actor entry without its digest does not read"), FUCPrepared::Parse(Edited([](FJsonObject& O) {
        O.GetObjectField(TEXT("actor"))->RemoveField(TEXT("pack_digest"));
    }), Back, Error));
    TestFalse(TEXT("an actor that is no object does not read"), FUCPrepared::Parse(Edited([](FJsonObject& O) {
        O.SetStringField(TEXT("actor"), TEXT("SCPacks/v2/actor.ucpack"));
    }), Back, Error));

    // Refused shallowly, one change each (with the level digests kept to the levels named, so only the change is at fault).
    auto Refused = [&](const TCHAR* What, FUCPrepared Changed, bool bDigest = true) {
        if (bDigest) Digest(Changed);
        const FString Why = Changed.Problem(nullptr, All);
        TestFalse(FString(What) + TEXT(" is refused"), Why.IsEmpty());
        if (!Why.IsEmpty()) AddInfo(FString(What) + TEXT(": ") + Why);
    };
    {
        FUCPrepared X = R;
        X.Format = FUCPrepared::RecordFormat - 1;
        Refused(TEXT("a record of the format before"), X);
    }
    {
        FUCPrepared X = R;
        X.Environments.RemoveAt(2);
        Refused(TEXT("an omitted environment"), X);
        X = R;
        X.Environments.Add(FUCPrepared::FEnvironmentEntry(R.Environments[2]));
        X.Environments[3].Source = TEXT("Data/ObjectContainers/t/d/env_d.socpak");
        X.Environments[3].Level = USCViewerSubsystem::EnvironmentLevelPath(X.Environments[3].Source);
        X.Environments[3].Pack = FUCPrepared::EnvironmentPackPath(TEXT("v2"), 3);
        Refused(TEXT("an extra environment"), X);
        X = R;
        X.Environments.Swap(0, 2);
        Swap(X.Environments[0].Pack, X.Environments[2].Pack);
        Refused(TEXT("reordered environments"), X);
        X = R;
        X.Environments[0].Source = TEXT("ObjectContainers/t/a/ENV_A.socpak"); // same_container, but not the definition's spelling
        X.Environments[0].Level = USCViewerSubsystem::EnvironmentLevelPath(X.Environments[0].Source);
        Refused(TEXT("an environment in another spelling than its definition's"), X);
        X = R;
        Swap(X.Environments[1].Level, X.Environments[0].Level);
        X.EnvironmentLevel = X.Environments[1].Level;
        X.TraversalClips = USCViewerSubsystem::TraversalClipsPath(X.PlayerLevel, X.VehicleLevel, X.EnvironmentLevel);
        Refused(TEXT("two environments' levels swapped (and the singular alias updated)"), X);
    }
    {
        FUCPrepared X = R;
        X.Vehicles.RemoveAt(1);
        Refused(TEXT("an omitted vehicle"), X);
        X = R;
        X.Vehicles.Add(FUCPrepared::FVehicleEntry(R.Vehicles[1]));
        X.Vehicles[2].Record = TEXT("RSI_Aurora_MR");
        X.Vehicles[2].Level = FUCPrepared::VehicleLevelPath(X.Vehicles[2].Record, FString());
        X.Vehicles[2].Pack = FUCPrepared::VehiclePackPath(TEXT("v2"), 2);
        Refused(TEXT("an extra vehicle"), X);
        X = R;
        X.Vehicles.Swap(0, 1);
        Swap(X.Vehicles[0].Pack, X.Vehicles[1].Pack);
        Refused(TEXT("reordered vehicles"), X);
        X = R;
        X.Vehicles.Add(FUCPrepared::FVehicleEntry(R.Vehicles[0]));
        X.Vehicles[2].Record = TEXT("crus_starlifter_c2");
        X.Vehicles[2].PaintKey.Reset();
        X.Vehicles[2].Level = FUCPrepared::VehicleLevelPath(X.Vehicles[2].Record, FString());
        X.Vehicles[2].Pack = FUCPrepared::VehiclePackPath(TEXT("v2"), 2);
        Refused(TEXT("a class listed twice in another case"), X);
        X = R;
        X.Vehicles[1].Level = X.Vehicles[0].Level;
        Refused(TEXT("a vehicle entry naming another ship's level (the Golem at the C2 map)"), X);
        X = R;
        X.Vehicles[0].Level = FUCPrepared::VehicleLevelPath(X.Vehicles[0].Record, TEXT("crus_starlifter_ghoul_89abcdef"));
        X.VehicleLevel = X.Vehicles[0].Level;
        X.TraversalClips = USCViewerSubsystem::TraversalClipsPath(X.PlayerLevel, X.VehicleLevel, X.EnvironmentLevel);
        Refused(TEXT("a vehicle entry naming another paint key's level"), X);
        X = R;
        X.Vehicles[0].PaintKey.Reset();
        X.Vehicles[0].Level = FUCPrepared::VehicleLevelPath(X.Vehicles[0].Record, FString());
        X.VehicleLevel = X.Vehicles[0].Level;
        X.TraversalClips = USCViewerSubsystem::TraversalClipsPath(X.PlayerLevel, X.VehicleLevel, X.EnvironmentLevel);
        Refused(TEXT("the default paint for a scenario with a skin"), X);
        X = R;
        X.Vehicles[1].PaintKey = TEXT("drak_golem_ghoul_00000000");
        X.Vehicles[1].Level = FUCPrepared::VehicleLevelPath(X.Vehicles[1].Record, X.Vehicles[1].PaintKey);
        Refused(TEXT("a paint on another class than the pilot's"), X);
    }
    {
        FUCPrepared X = R;
        X.EnvironmentLevel = X.Environments[0].Level;
        Refused(TEXT("a singular environment level that is not the start environment's"), X);
        X = R;
        X.EnvironmentPackDigest = X.Environments[0].PackDigest;
        Refused(TEXT("a singular environment pack digest that is not the start environment's"), X);
        X = R;
        X.VehiclePackDigest = X.Vehicles[1].PackDigest;
        Refused(TEXT("a singular vehicle pack digest that is not the pilot ship's"), X);
        X = R;
        X.VehicleLevel = X.Vehicles[1].Level;
        Refused(TEXT("a singular vehicle level that is not the pilot ship's"), X);
    }
    {
        FUCPrepared X = R;
        X.Environments[0].Pack = FUCPrepared::EnvironmentPackPath(TEXT("other"), 0);
        Refused(TEXT("an environment pack of another scenario's place"), X);
        X = R;
        X.Vehicles[0].Pack = FUCPrepared::VehiclePackPath(TEXT("v2"), 1);
        Refused(TEXT("a vehicle pack of another index"), X);
        X = R;
        X.World->Pack = TEXT("SCPacks/v2/world2.ucpack");
        Refused(TEXT("a world pack elsewhere"), X);
        X = R;
        X.Bundle->Pack = FUCPrepared::BundlePackPath(TEXT("V2"));
        Refused(TEXT("a bundle path in another case"), X);
        X = R;
        X.World.Reset();
        Refused(TEXT("no world though the definition names one"), X);
        X = R;
        X.Bundle.Reset();
        Refused(TEXT("no bundle"), X);
        // WP-F8 §3.5: the actor pack, recorded at its place, its digest the bundle's last input.
        X = R;
        X.Actor.Reset();
        X.Bundle->Inputs = X.BundleInputs();
        Refused(TEXT("no actor pack (the bundle's inputs without it)"), X);
        X = R;
        X.Actor->Pack = FUCPrepared::ActorPackPath(TEXT("other"));
        Refused(TEXT("an actor pack of another scenario's place"), X);
        X = R;
        X.Actor->PackDigest = TEXT("not-a-digest");
        Refused(TEXT("an actor pack digest that is none"), X);
        X = R;
        X.Bundle->Inputs.Pop();
        Refused(TEXT("bundle inputs without the actor digest"), X);
        X = R;
        {
            const FString ActorInput = X.Bundle->Inputs.Pop();
            X.Bundle->Inputs.Insert(ActorInput, 0);
        }
        Refused(TEXT("the actor digest first, not last"), X);
        X = R;
        X.Actor->PackDigest = DigestOf(TEXT("another actor pack"));
        Refused(TEXT("an actor pack digest the bundle did not merge"), X);
        X = R;
        X.World->Route = TEXT("World/other-route.json");
        Refused(TEXT("another route"), X);
        X = R;
        X.Bundle->Inputs.Swap(1, 2);
        Refused(TEXT("bundle inputs reordered"), X);
        X = R;
        X.Bundle->Inputs.RemoveAt(0);
        Refused(TEXT("a bundle input dropped"), X);
        X = R;
        X.Environments[1].PackDigest = TEXT("not-a-digest");
        Refused(TEXT("a pack digest that is none"), X);
    }
    {
        auto Placed = [&](const TCHAR* What, TFunctionRef<void(FUCPrepared::FPlacementEntry&)> Change, int32 Index = 2) {
            FUCPrepared X = R;
            Change(X.Placements[Index]);
            Refused(What, X);
        };
        Placed(TEXT("a placement's vehicle index out of range"), [](auto& P) { P.VehicleIndex = 7; });
        Placed(TEXT("a placement's environment index out of range"), [](auto& P) { P.EnvironmentIndex = 9; });
        Placed(TEXT("a placement's vehicle index at another class (in range)"), [](auto& P) { P.VehicleIndex = 0; });
        Placed(TEXT("a placement's vehicle not the definition's"), [](auto& P) { P.Vehicle = TEXT("CRUS_Starlifter_C2"); P.VehicleIndex = 0; });
        Placed(TEXT("a placement's landing area not the definition's"), [](auto& P) { P.LandingArea = TEXT("xxxx-1"); P.Pad = TEXT("interior/2:mount/xxxx-1"); });
        Placed(TEXT("a placement's pilot flag not the definition's"), [](auto& P) { P.bPilot = true; });
        Placed(TEXT("a placement's environment not its index's (in range)"), [](auto& P) { P.EnvironmentIndex = 1; });
        Placed(TEXT("a placement's environment index not its environment's (in range)"), [](auto& P) { P.Environment = EnvA; });
        Placed(TEXT("a placement's pad another landing area's"), [](auto& P) { P.Pad = TEXT("interior/2:mount/aaaa-1"); });
        Placed(TEXT("a placement's pad without a mount"), [](auto& P) { P.Pad = TEXT("/cccc-1"); });
        Placed(TEXT("a placement numbered out of order"), [](auto& P) { P.Id = 1; });
        Placed(TEXT("the pilot outside the start environment"), [](auto& P) { P.EnvironmentIndex = 0; P.Environment = EnvA; P.Pad = TEXT("interior/0:mount/bbbb-1"); }, 0);
        FUCPrepared X = R;
        X.Placements.RemoveAt(1);
        Refused(TEXT("an omitted placement"), X);
    }
    {
        FUCPrepared X = R;
        X.LevelDigests.Remove(X.Environments[1].Level);
        Refused(TEXT("a level digest missing"), X, false);
        X = R;
        X.LevelDigests.Add(TEXT("/Game/SC/Ships/Maps/RSI_Aurora_MR"), DigestOf(TEXT("x")));
        Refused(TEXT("a level digest for a level the record does not name"), X, false);
        X = R;
        X.LevelDigests[X.PlayerLevel] = TEXT("0");
        Refused(TEXT("a level digest that is none"), X, false);
        X = R;
        X.ProvenanceStampFormat = FUCPrepared::StampFormat - 1;
        Refused(TEXT("provenance in another stamp format"), X);
        X = R;
        X.ProvenanceWriter.Reset();
        Refused(TEXT("provenance without its writer"), X);
    }
    {
        // Another scenario's body (and the clips read for it), each with a valid digest: refused, the definition names this body.
        FUCPrepared X = R;
        X.PlayerLevel = USCViewerSubsystem::PlayerLevelPath(TEXT("female"), TEXT("Data/Scripts/L.xml"), {}, true);
        X.TraversalClips = USCViewerSubsystem::TraversalClipsPath(X.PlayerLevel, X.VehicleLevel, X.EnvironmentLevel);
        Refused(TEXT("player_level from another body"), X);
        X = R;
        X.TraversalClips = USCViewerSubsystem::TraversalClipsPath(X.PlayerLevel, X.VehicleLevel, X.Environments[0].Level);
        Refused(TEXT("traversal clips for another environment"), X);
    }
    TestTrue(TEXT("a missing non-start environment level"),
             R.Problem(nullptr, [&](const FString& L) { return L != R.Environments[0].Level; }).Contains(R.Environments[0].Level));
    TestTrue(TEXT("a missing non-pilot vehicle level"),
             R.Problem(nullptr, [&](const FString& L) { return L != R.Vehicles[1].Level; }).Contains(R.Vehicles[1].Level));

    // A single-environment record (as c2_hangar's): one environment, one vehicle, no world.
    FUCScenario One;
    TestTrue(TEXT("a single-environment definition"), FUCScenario::Parse(TEXT("one"), Definition(FString()), FString(), One, Error));
    const FUCPrepared Single = Complete(One, TEXT("one"));
    TestTrue(TEXT("... its record: one environment, one vehicle, no world"),
             Single.Environments.Num() == 1 && Single.Vehicles.Num() == 1 && !Single.World && Single.Placements.IsEmpty());
    // WP-F8 §3.5 / §10 PR 1 "Every reader": a worldless record has a bundle too, its inputs the environments, the vehicles
    // and the actor digest, in that order.
    TestTrue(TEXT("... a bundle and an actor pack, the inputs environment, vehicle, actor"),
             Single.Bundle && Single.Actor && Single.Actor->Pack == TEXT("SCPacks/one/actor.ucpack") &&
                 Single.Bundle->Inputs == TArray<FString>{Single.Environments[0].PackDigest, Single.Vehicles[0].PackDigest, Single.Actor->PackDigest});
    TestEqual(TEXT("... runs"), Single.Problem(nullptr, All), FString());
    {
        FUCPrepared SingleBack;
        TestTrue(TEXT("... round-trips with its bundle and actor pack: ") + Error,
                 FUCPrepared::Parse(Single.ToJson(), SingleBack, Error) && SingleBack.ToJson() == Single.ToJson() && SingleBack.Bundle && SingleBack.Actor &&
                     !SingleBack.World);
        TestEqual(TEXT("... and still runs"), SingleBack.Problem(nullptr, All), FString());
    }
    {
        FUCPrepared X = Single;
        X.World = R.World;
        Refused(TEXT("a world the definition does not name"), X);
        X = Single;
        X.World = R.World;
        X.Bundle->Inputs = X.BundleInputs();
        Refused(TEXT("a world the definition does not name, merged into the bundle"), X);
        X = Single;
        X.Bundle.Reset();
        Refused(TEXT("a worldless record without a bundle"), X);
        X = Single;
        X.Actor.Reset();
        X.Bundle->Inputs = X.BundleInputs();
        Refused(TEXT("a worldless record without an actor pack"), X);
        X = Single;
        X.Bundle->Inputs.Pop();
        Refused(TEXT("a worldless bundle without the actor digest"), X);
        X = Single;
        X.Bundle->Inputs.Insert(DigestOf(FUCPrepared::WorldPackPath(TEXT("one"))), 0);
        Refused(TEXT("a worldless bundle with a world digest first"), X);
        X = Single;
        X.Bundle->Inputs.Swap(0, 1);
        Refused(TEXT("a worldless bundle's inputs out of order (the vehicle before the environment)"), X);
        X = Single;
        X.Bundle->Inputs.Swap(1, 2);
        Refused(TEXT("a worldless bundle's inputs out of order (the actor before the vehicle)"), X);
        X = Single;
        X.Bundle->Pack = FUCPrepared::BundlePackPath(TEXT("v2"));
        Refused(TEXT("a worldless bundle under another scenario's id"), X);
        X = Single;
        X.Environments.Reset();
        Refused(TEXT("its environment omitted"), X);
        X = Single;
        X.Environments[0].Pack = FUCPrepared::EnvironmentPackPath(TEXT("v2"), 0);
        Refused(TEXT("its pack under another scenario's id"), X);
    }

    // Several environments and no world: the bundle's inputs are every environment in its order, the vehicle, the actor.
    {
        FUCScenario Three;
        TestTrue(TEXT("a worldless definition with three environments: ") + Error,
                 FUCScenario::Parse(TEXT("three"), Seated(FString::Printf(TEXT("{\"name\": \"T\", \"vehicle\": \"CRUS_Starlifter_C2\", \"environments\": [\"%s\", \"%s\", \"%s\"], ")
                                                                   TEXT("\"start_environment\": 1}"), EnvA, EnvB, EnvC)),
                                    FString(), Three, Error));
        const FUCPrepared Worldless = Complete(Three, TEXT("three"));
        TestTrue(TEXT("... its bundle: environments 0, 1, 2, the vehicle, the actor"),
                 !Worldless.World && Worldless.Bundle &&
                     Worldless.Bundle->Inputs == TArray<FString>{Worldless.Environments[0].PackDigest, Worldless.Environments[1].PackDigest,
                                                                 Worldless.Environments[2].PackDigest, Worldless.Vehicles[0].PackDigest, Worldless.Actor->PackDigest});
        TestEqual(TEXT("... runs"), Worldless.Problem(nullptr, All), FString());
        FUCPrepared X = Worldless;
        X.Bundle->Inputs.Swap(0, 2);
        Refused(TEXT("a worldless bundle's environments reordered"), X);
        X = Worldless;
        X.Bundle->Inputs.RemoveAt(1);
        Refused(TEXT("a worldless bundle without one environment"), X);
    }

    // A definition with no environment (the map's own hangar, or a cargo setup in space): an empty environments list.
    FUCScenario None;
    TestTrue(TEXT("a definition with an empty environments list"),
             FUCScenario::Parse(TEXT("none"), Seated(TEXT("{\"vehicle\": \"CRUS_Starlifter_C2\", \"environments\": []}")), FString(), None, Error));
    {
        const FUCPrepared Bare = Complete(None, TEXT("none"));
        FUCPrepared BareBack;
        TestTrue(TEXT("... its record round-trips with no environment entry: ") + Error,
                 FUCPrepared::Parse(Bare.ToJson(), BareBack, Error) && BareBack.Environments.IsEmpty() && BareBack.EnvironmentLevel.IsEmpty() &&
                     BareBack.EnvironmentPackDigest.IsEmpty());
        TestTrue(TEXT("... its bundle the vehicle and the actor"), BareBack.Bundle && BareBack.Actor &&
                                                                    BareBack.Bundle->Inputs == TArray<FString>{BareBack.Vehicles[0].PackDigest, BareBack.Actor->PackDigest});
        TestEqual(TEXT("... and runs"), BareBack.Problem(nullptr, All), FString());
    }

    // The record is the requested scenario's (FUCPrepared::Load), even with an identical definition.
    {
        const FString Id = TEXT("SCTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        const FString File = FUCPrepared::File(Id);
        ON_SCOPE_EXIT { IFileManager::Get().Delete(*File, false, true, true); };
        FUCPrepared Other = Complete(One, TEXT("one"));
        TestTrue(TEXT("a record written under another id"), FFileHelper::SaveStringToFile(Other.ToJson(), *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
        FUCPrepared Loaded;
        TestFalse(TEXT("... is refused by its id"), FUCPrepared::Load(Id, Loaded, Error));
        TestTrue(TEXT("... saying whose it is"), Error.Contains(TEXT("scenario one")));
        const FUCPrepared Own = Complete(One, Id);
        TestTrue(TEXT("its own record"), FFileHelper::SaveStringToFile(Own.ToJson(), *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
        TestTrue(TEXT("... loads: ") + Error, FUCPrepared::Load(Id, Loaded, Error));
        TestEqual(TEXT("... and runs"), Loaded.Problem(nullptr, All), FString());
        TestFalse(TEXT("... but not as another case of its id"), FUCPrepared::Load(Id.ToLower(), Loaded, Error));
    }

    // Levels and paints: the shared helpers, the prep-only build check.
    FSCPaintVariant Paint;
    Paint.DisplayName = TEXT("Starlifter Pirate");
    Paint.PaletteId = TEXT("crus_starlifter_pirate");
    const FString Key = FUCPrepared::PaintKey(Paint);
    TestTrue(TEXT("a paint key: ") + Key, Key.StartsWith(TEXT("crus_starlifter_pirate_")) && Key.Len() == FString(TEXT("crus_starlifter_pirate_")).Len() + 8);
    FSCPaintVariant Renamed = Paint;
    Renamed.DisplayName = TEXT("Starlifter Pirate!");
    TestNotEqual(TEXT("... another for a paint that differs only in its name"), FUCPrepared::PaintKey(Renamed), Key);
    TestEqual(TEXT("a vehicle's level from its class and key"), FUCPrepared::VehicleLevelPath(TEXT("CRUS_Starlifter_C2"), Key),
              USCViewerSubsystem::ShipLevelPath(TEXT("CRUS_Starlifter_C2"), Key));
    TestEqual(TEXT("... the default paint's"), FUCPrepared::VehicleLevelPath(TEXT("CRUS_Starlifter_C2"), FString()), FString(TEXT("/Game/SC/Ships/Maps/CRUS_Starlifter_C2")));
    TestFalse(TEXT("a level that does not exist is built from no build"), FUCPrepared::IsLevelBuiltFrom(TEXT("/Game/SCTest_none/Level"), TEXT("build")));
    TestFalse(TEXT("... nor is any level from an empty build"), FUCPrepared::IsLevelBuiltFrom(R.VehicleLevel, FString()));
    return true;
}

// WP-F8 §8: the prepared start in the record — read and written, and the shallow check (identities only): present exactly
// when the definition names player.start_seat, on the primary vehicle, with the definition's seat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPreparedStartTest, "SCBridge.Scenario.PreparedStart",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FUCPreparedStartTest::RunTest(const FString&)
{
    // WP-F8 §8 (implementation note i29): a seated start (the default), a seated start with its exit witness, a standing
    // start; the first-person rule at source load.
    const FString Seat = TEXT("child/25:CRUS_Starlifter_SCItem_Seat_Pilot/pilot_sit_pos");
    FUCScenario Source;
    FString Error;
    TestTrue(TEXT("a definition naming a start seat"),
             FUCScenario::Parse(TEXT("t"), Definition(FString::Printf(TEXT(", \"player\": {\"camera\": \"first\", \"start_seat\": \"%s\"}"), *Seat)), FString(), Source, Error));
    TestTrue(TEXT("... reads it, seated, no witness"), Source.StartSeat == Seat && Source.StartMode == TEXT("seated") && !Source.bExitWitness);
    FUCScenario Bad;
    TestFalse(TEXT("a start seat that is no string"), FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": {\"start_seat\": 3}")), FString(), Bad, Error));
    // The first-person rule (finding r10-13): the effective camera first (given or absent) needs a start seat; orbit does not.
    const FString NoSeat = FString::Printf(TEXT("{\"vehicle\": \"V\", \"environment\": \"%s\"%s}"), Hangar, TEXT("%s"));
    TestFalse(TEXT("first person without a start seat"), FUCScenario::Parse(TEXT("t"), NoSeat.Replace(TEXT("%s"), TEXT(", \"player\": {\"camera\": \"first\"}")), FString(), Bad, Error));
    TestTrue(TEXT("... named"), Error.Contains(TEXT("start_seat")));
    TestFalse(TEXT("no player block (first person by default)"), FUCScenario::Parse(TEXT("t"), NoSeat.Replace(TEXT("%s"), TEXT("")), FString(), Bad, Error));
    TestTrue(TEXT("orbit without a start seat"), FUCScenario::Parse(TEXT("t"), NoSeat.Replace(TEXT("%s"), TEXT(", \"player\": {\"camera\": \"orbit\"}")), FString(), Bad, Error));
    TestFalse(TEXT("a start mode that is neither"),
              FUCScenario::Parse(TEXT("t"), Definition(FString::Printf(TEXT(", \"player\": {\"start_seat\": \"%s\", \"start_mode\": \"lying\"}"), *Seat)), FString(), Bad, Error));
    TestFalse(TEXT("an exit witness on a standing start"),
              FUCScenario::Parse(TEXT("t"), Definition(FString::Printf(TEXT(", \"player\": {\"start_seat\": \"%s\", \"start_mode\": \"standing\", \"exit_witness\": true}"), *Seat)),
                                 FString(), Bad, Error));
    TestFalse(TEXT("an exit witness that is no boolean"),
              FUCScenario::Parse(TEXT("t"), Definition(FString::Printf(TEXT(", \"player\": {\"start_seat\": \"%s\", \"exit_witness\": \"yes\"}"), *Seat)), FString(), Bad, Error));
    TestFalse(TEXT("a start mode without a start seat"),
              FUCScenario::Parse(TEXT("t"), NoSeat.Replace(TEXT("%s"), TEXT(", \"player\": {\"camera\": \"orbit\", \"start_mode\": \"seated\"}")), FString(), Bad, Error));
    // Astra r3 of PR #107, finding 16: the same malformed definitions as scenario_verify_tests.rs refuses.
    TestFalse(TEXT("an exit witness without a start seat"),
              FUCScenario::Parse(TEXT("t"), NoSeat.Replace(TEXT("%s"), TEXT(", \"player\": {\"camera\": \"orbit\", \"exit_witness\": true}")), FString(), Bad, Error));
    TestFalse(TEXT("a start mode that is no string"),
              FUCScenario::Parse(TEXT("t"), Definition(FString::Printf(TEXT(", \"player\": {\"start_seat\": \"%s\", \"start_mode\": 42}"), *Seat)), FString(), Bad, Error));
    TestFalse(TEXT("a start seat that is no string"),
              FUCScenario::Parse(TEXT("t"), NoSeat.Replace(TEXT("%s"), TEXT(", \"player\": {\"camera\": \"orbit\", \"start_seat\": 7}")), FString(), Bad, Error));
    TestFalse(TEXT("a player that is no object"),
              FUCScenario::Parse(TEXT("t"), NoSeat.Replace(TEXT("%s"), TEXT(", \"player\": []")), FString(), Bad, Error));

    auto All = [](const FString&) { return true; };
    FUCPrepared R = Complete(Source, TEXT("t"));
    R.PlayerStart.Reset();
    TestTrue(TEXT("no player_start: refused"), R.Problem(nullptr, All).Contains(TEXT("player_start")));
    FUCPrepared::FPlayerStartEntry P;
    P.Seat = Seat;
    R.PlayerStart = P;
    TestEqual(TEXT("a seated start: runs"), R.Problem(nullptr, All), FString());
    FUCPrepared Back;
    TestTrue(TEXT("the seated start round-trips"), FUCPrepared::Parse(R.ToJson(), Back, Error) && Back.PlayerStart.IsSet() && Back.PlayerStart->Seat == Seat &&
                                                       Back.PlayerStart->Mode == TEXT("seated") && !Back.PlayerStart->bExit);
    FUCPrepared Other = R;
    Other.PlayerStart->Seat = TEXT("child/23:CRUS_Starlifter_SCItem_Seat_CoPilot/copilot_sit_pos");
    TestTrue(TEXT("another seat than the definition's: refused"), Other.Problem(nullptr, All).Contains(TEXT("its definition at")));
    FUCPrepared Second = R;
    Second.PlayerStart->VehicleIndex = 1;
    TestTrue(TEXT("a start on another vehicle: refused"), Second.Problem(nullptr, All).Contains(TEXT("primary vehicle")));
    FUCPrepared Standing = R;
    Standing.PlayerStart->Mode = TEXT("standing");
    TestTrue(TEXT("another mode than the definition's: refused"), Standing.Problem(nullptr, All).Contains(TEXT("its definition seated")));
    FUCPrepared Exit = R;
    Exit.PlayerStart->bExit = true;
    TestTrue(TEXT("an exit a seated start does not derive: refused"), Exit.Problem(nullptr, All).Contains(TEXT("without exit_witness")));

    // The exit witness (c2_hangar): the exit's feet and facing recorded and round-tripped.
    FUCScenario Witness;
    TestTrue(TEXT("a seated start with its exit witness"),
             FUCScenario::Parse(TEXT("t"), Definition(FString::Printf(TEXT(", \"player\": {\"start_seat\": \"%s\", \"exit_witness\": true}"), *Seat)), FString(), Witness, Error) &&
                 Witness.bExitWitness);
    FUCPrepared W = Complete(Witness, TEXT("t"));
    W.PlayerStart = P;
    TestTrue(TEXT("... without its exit: refused"), W.Problem(nullptr, All).Contains(TEXT("though its start derives them")));
    W.PlayerStart->bExit = true;
    W.PlayerStart->FeetMm = FIntVector(34802, -261, -1651);
    W.PlayerStart->FacingUdeg = 180003319;
    TestEqual(TEXT("... with it: runs"), W.Problem(nullptr, All), FString());
    TestTrue(TEXT("... and round-trips"), FUCPrepared::Parse(W.ToJson(), Back, Error) && Back.PlayerStart->bExit && Back.PlayerStart->FeetMm == W.PlayerStart->FeetMm &&
                                              Back.PlayerStart->FacingUdeg == W.PlayerStart->FacingUdeg);

    FUCScenario Plain;
    TestTrue(TEXT("an orbit definition without a start seat"),
             FUCScenario::Parse(TEXT("t"), Definition(TEXT(", \"player\": [], \"x\": 0")).Replace(TEXT("\"player\": [], "), TEXT("\"player\": {\"camera\": \"orbit\"}, ")), FString(), Plain, Error));
    FUCPrepared Extra = Complete(Plain, TEXT("t"));
    Extra.PlayerStart = P;
    TestTrue(TEXT("a start its definition does not name: refused"), Extra.Problem(nullptr, All).Contains(TEXT("names no player.start_seat")));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
