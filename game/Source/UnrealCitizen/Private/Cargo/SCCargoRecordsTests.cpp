// Automation tests of what a cargo scenario takes from the game's data: its tractor record (SCBridge.Cargo.TractorRecord)
// and the effects on its boxes by what they are made of (SCBridge.Cargo.SurfaceEffects). The package reader's cargo fields
// (SCBridge.Cargo.ReaderFields) are the shared plugin's (SCCargoReaderTests.cpp).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Cargo/SCCargoFxMapping.h"
#include "Cargo/SCCargoScenario.h"
#include "Cargo/SCCargoSubsystem.h"
#include "SCCargoTestArchive.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoTractorRecordTest, "SCBridge.Cargo.TractorRecord", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCCargoTractorRecordTest::RunTest(const FString&)
{
    const FString Record = SCCargoTestTractorRecord();
    FSCCargoDroneDefinition D;
    D.TractorRecord = TEXT("EntityClassDefinition.synthetic_tool");
    D.TractorAction = TEXT("Beam");
    FString Error;
    TestTrue(TEXT("the named action is found"), D.ApplyTractorRecord(Record, Error));
    TestEqual(TEXT("force from the record"), D.MaxForceN, 1000.0);
    TestEqual(TEXT("distances"), FVector(D.MinDistanceM, D.MaxDistanceM, D.FullStrengthDistanceM), FVector(0.25, 40, 2));
    TestEqual(TEXT("volume fields kept"), FVector2D(D.MaxVolume, D.VolumeForceCoefficient), FVector2D(7, 0.5));
    TestEqual(TEXT("cone"), D.MaxAngleDeg, 35.0);
    TestEqual(TEXT("beam effect"), D.BeamEffect, FString(TEXT("g2|lib/a.beam")));
    TestEqual(TEXT("muzzle effect"), D.MuzzleEffect, FString(TEXT("g1|lib/a.muzzle")));
    TestEqual(TEXT("hit effect"), D.HitEffectName, FString(TEXT("Custom_Hit")));
    TestTrue(TEXT("strengths read"), D.Strengths.bSet);
    TestEqual(TEXT("strengths"), FVector(D.Strengths.Stable, D.Strengths.Unstable, D.Strengths.NoTarget), FVector(0.9, 0.4, 0.1));
    TestEqual(TEXT("impact strengths and blend"), FVector(D.Strengths.ImpactControlling, D.Strengths.ImpactInvalid, D.Strengths.BlendCoeff), FVector(0.8, 0.2, 3));
    // A record that does not do changes nothing, and the reason names it: there are no other values to go on with.
    auto Refused = [&](const TCHAR* What, const FString& Action, const FString& Json, const TCHAR* Named) {
        FSCCargoDroneDefinition Bad;
        Bad.TractorRecord = D.TractorRecord;
        Bad.TractorAction = Action;
        TestFalse(What, Bad.ApplyTractorRecord(Json, Error));
        TestTrue(FString(What) + TEXT(": the reason names the record and what is wrong: ") + Error, Error.Contains(D.TractorRecord) && Error.Contains(Named));
        TestTrue(FString(What) + TEXT(": no value is taken"), Bad.MaxForceN == 0 && Bad.MaxAngleDeg == 0 && Bad.BeamEffect.IsEmpty());
    };
    Refused(TEXT("an action the record lacks"), TEXT("Nope"), Record, TEXT("Nope"));
    Refused(TEXT("no record"), TEXT("Beam"), FString(), TEXT("missing"));
    Refused(TEXT("a record that does not read"), TEXT("Beam"), TEXT("{"), TEXT("JSON"));
    for (const TCHAR* Key : {TEXT("maxForce"), TEXT("minDistance"), TEXT("maxDistance"), TEXT("fullStrengthDistance"), TEXT("maxVolume"), TEXT("maxAngle")})
        Refused(*(FString(TEXT("an action without ")) + Key), TEXT("Beam"), Record.Replace(*(FString(TEXT("\"")) + Key + TEXT("\":")), TEXT("\"x\":")), Key);

    // The prep step's read: the record as the archive answers it, and a missing one fails by its name.
    FSCCargoTestArchive Archive;
    Archive.Records.Add(D.TractorRecord, Record);
    FSCCargoDroneDefinition Prepared;
    Prepared.TractorRecord = D.TractorRecord;
    Prepared.TractorRecordGuid = TEXT("a-guid");
    Prepared.TractorAction = TEXT("Beam");
    FString Json;
    TestTrue(TEXT("the prep step reads the record"), Prepared.ReadTractorRecord(Archive, Json, Error));
    TestTrue(TEXT("... and keeps it as answered"), Prepared.MaxForceN == 1000.0 && Json.Equals(Record, ESearchCase::CaseSensitive));
    Archive.Records.Empty();
    TestFalse(TEXT("a record the archive does not have fails the prep"), Prepared.ReadTractorRecord(Archive, Json, Error));
    TestTrue(TEXT("... by its name: ") + Error, Error.Contains(D.TractorRecord) && Json.IsEmpty());
    Archive.Records.Add(D.TractorRecord, Record);
    Prepared.TractorAction = TEXT("Nope");
    TestFalse(TEXT("a record without the action fails the prep"), Prepared.ReadTractorRecord(Archive, Json, Error));
    TestTrue(TEXT("... by its name: ") + Error, Error.Contains(D.TractorRecord) && Error.Contains(TEXT("Nope")) && Json.IsEmpty());

    // A setup names the record and the action; a number beside them is refused, not ignored.
    auto Setup = [](const TCHAR* Beam) {
        return FString::Printf(TEXT("{\"drone\": {\"tractor_beam\": {%s}, \"flight\": {\"max_speed_m_s\": 10, \"max_accel_m_s2\": 12, \"max_jerk_m_s3\": 30}}}"), Beam);
    };
    FSCCargoScenario S;
    TestTrue(TEXT("a setup with a record and an action"), FSCCargoScenario::Parse(Setup(TEXT("\"record\": \"r\", \"action\": \"a\"")), S, Error));
    TestTrue(TEXT("... has no value of the beam yet"), S.Drone.MaxForceN == 0 && S.Drone.TractorRecordName() == TEXT("r"));
    TestTrue(TEXT("a record by its GUID"), FSCCargoScenario::Parse(Setup(TEXT("\"record_guid\": \"g\", \"action\": \"a\"")), S, Error) && S.Drone.TractorRecordName() == TEXT("g"));
    TestFalse(TEXT("no record"), FSCCargoScenario::Parse(Setup(TEXT("\"action\": \"a\"")), S, Error));
    TestFalse(TEXT("no action"), FSCCargoScenario::Parse(Setup(TEXT("\"record\": \"r\"")), S, Error));
    for (const TCHAR* Key : {TEXT("max_force"), TEXT("min_distance"), TEXT("max_distance"), TEXT("full_strength_distance"), TEXT("max_volume"),
                             TEXT("volume_force_coefficient"), TEXT("max_angle")})
        TestTrue(FString(TEXT("a copied value: ")) + Key,
                 !FSCCargoScenario::Parse(Setup(*FString::Printf(TEXT("\"record\": \"r\", \"action\": \"a\", \"%s\": 1"), Key)), S, Error) && Error.Contains(Key));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoSurfaceEffectsTest, "SCBridge.Cargo.SurfaceEffects", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCCargoSurfaceEffectsTest::RunTest(const FString&)
{
    // Two boxes made of different things hit the same ship: each has the entry of its own surface group.
    FSCCargoTestArchive Archive;
    Archive.Xml.Add(TEXT("Data/Libs/MaterialEffects/MaterialEffects.xml"),
                    TEXT("<MaterialEffects><CustomEffects>")
                    TEXT("<Effect name=\"Ship_Hit\"><SurfaceTypeGroup name=\"Metal\" fx=\"lib:metal_hit\"/><SurfaceTypeGroup name=\"plastic\" fx=\"lib:plastic_hit\"/></Effect>")
                    TEXT("<Effect name=\"Custom_Hit\"><SurfaceTypeGroup name=\"metal\" fx=\"lib:beam\"/><SurfaceTypeGroup name=\"plastic\" fx=\"lib:beam\"/></Effect>")
                    TEXT("</CustomEffects></MaterialEffects>"));
    auto Entry = [&](const TCHAR* Name, const TCHAR* Scale) {
        Archive.Entries.Add(FString(TEXT("lib:")) + Name, FString::Printf(TEXT("{\"particles\": [{\"reference\": \"g|lib/fx.%s\", \"attributes\": {\"minscale\": \"%s\", \"maxscale\": \"%s\"}}]}"), Name, Scale, Scale));
    };
    Entry(TEXT("metal_hit"), TEXT("3"));
    Entry(TEXT("plastic_hit"), TEXT("2"));
    Entry(TEXT("beam"), TEXT("1"));
    Archive.Records.Add(TEXT("EntityClassDefinition.Ship"), TEXT("{\"Components\": [{\"__type\": \"CollisionMFXEntityParams\", \"customEffect\": \"Ship_Hit\"}]}"));
    Archive.Records.Add(TEXT("EntityClassDefinition.Rock"), TEXT("{\"Components\": []}"));
    FSCCargoDroneDefinition Drone;
    Drone.HitEffectName = TEXT("Custom_Hit");
    FSCCargoFxMapping M;
    FString Error;
    TestTrue(TEXT("resolved: ") + Error, FSCCargoFxMapping::Resolve(Archive, Drone, {TEXT("Ship"), TEXT("Rock"), TEXT("Ship")}, {TEXT("metal"), TEXT("plastic")}, M, Error));
    TestEqual(TEXT("both surfaces"), M.Groups.Num(), 2);
    if (M.Groups.Num() != 2) return false;
    const FSCCargoFxMapping::FGroup &Metal = M.Groups[TEXT("metal")], &Plastic = M.Groups[TEXT("plastic")];
    TestEqual(TEXT("a metal box on the ship"), Metal.Contacts.FindRef(TEXT("Ship")).Reference, FString(TEXT("g|lib/fx.metal_hit")));
    TestEqual(TEXT("a plastic box on the same ship"), Plastic.Contacts.FindRef(TEXT("Ship")).Reference, FString(TEXT("g|lib/fx.plastic_hit")));
    TestTrue(TEXT("... each with its entry's scale"), Metal.Contacts.FindRef(TEXT("Ship")).MinScale == 3.f && Plastic.Contacts.FindRef(TEXT("Ship")).MinScale == 2.f);
    TestTrue(TEXT("the beam's hit on both"), Metal.Hit.Reference == TEXT("g|lib/fx.beam") && Plastic.Hit.Reference == Metal.Hit.Reference);
    TestTrue(TEXT("an obstacle without a contact effect is known to have none"), Metal.Contacts.Contains(TEXT("Rock")) && Metal.Contacts[TEXT("Rock")].Reference.IsEmpty());
    TestEqual(TEXT("each entry is read once"), Archive.Asked.FilterByPredicate([](const FString& A) { return A == TEXT("lib:beam"); }).Num(), 1);
    // A read that fails is an error, not "no effect".
    Archive.Entries.Remove(TEXT("lib:plastic_hit"));
    TestFalse(TEXT("an entry that cannot be read"), FSCCargoFxMapping::Resolve(Archive, Drone, {TEXT("Ship")}, {TEXT("metal"), TEXT("plastic")}, M, Error));
    TestTrue(TEXT("... is named: ") + Error, Error.Contains(TEXT("lib:plastic_hit")));
    TestTrue(TEXT("... and is not asked for when no box is made of it"), FSCCargoFxMapping::Resolve(Archive, Drone, {TEXT("Ship")}, {TEXT("metal")}, M, Error));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoScenarioEnvironmentTest, "SCBridge.Cargo.ScenarioEnvironment", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCCargoScenarioEnvironmentTest::RunTest(const FString&)
{
    FSCCargoScenario S;
    S.Environment = TEXT("Data/x/hangar_xltop_001.socpak");
    using C = USCCargoSubsystem;
    TestTrue(TEXT("a setup's hangar replaces the restored one"), C::TakesScenarioEnvironment(TEXT("-SCCargoScenario=c2_hangar"), false, S));
    TestFalse(TEXT("-SCEnvironment names the hangar"), C::TakesScenarioEnvironment(TEXT("-SCCargoScenario=c2_hangar -SCEnvironment=y.socpak"), false, S));
    TestFalse(TEXT("-SCLoad names the scene"), C::TakesScenarioEnvironment(TEXT("-SCCargoScenario=c2_hangar -SCLoad=X"), false, S));
    TestFalse(TEXT("a game scenario owns the scene"), C::TakesScenarioEnvironment(TEXT("-Scenario=c2_hangar"), true, S));
    FSCCargoScenario Space = S;
    Space.bSpace = true;
    TestFalse(TEXT("a setup in space"), C::TakesScenarioEnvironment(TEXT("-SCCargoScenario=hull_a_space"), false, Space));
    FSCCargoScenario None;
    TestFalse(TEXT("a setup without an environment"), C::TakesScenarioEnvironment(TEXT("-SCCargoScenario=x"), false, None));
    return true;
}
#endif
