// WP-F10 PR 1 (docs/work-packages/WP-F10-scenario.md §8): the level manifest on a two-level fixture, the deep paint check,
// and Problem(Deep)'s refusals on a prepared scenario's own files (each changed, checked and restored byte for byte).
//   UnrealCitizen.Prepare.LevelManifest   two synthetic prepared levels sharing one asset, each with its loose audio
//   UnrealCitizen.Prepare.DeepPaint       PaintProblem with a stand-in resolver (no archive)
//   UnrealCitizen.Prepare.DeepRefusals    -UCDeepScenario=<id> (default golem_showcase): the record passes, then each change
//                                         (with a world: also the route file, a moved placement, the world section renamed)
//                                         is refused and the restored files pass again; with a terrain level (PR 2) each
//                                         terrain stamp value, a substituted frame, another texels, a rebuilt writer (which
//                                         runs nothing) and, given out/f10pr2/vehicle-change/, a bundle with only a vehicle
//                                         section changed (the glb byte-identical, the old stamp refused)
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "SCCookLibrary.h"
#include "SCPrepareDeep.h"
#include "SCSceneManifest.h"
#include "SCSeatRecords.h"
#include "SCPrepareTerrain.h"
#include "UCScenario.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/FileManager.h"
#include "Hash/Blake3.h"
#include "LevelEditorSubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/** BLAKE3 of a file's bytes, computed here (independently of SCPrepareDeep::FileDigest). */
FString HashOf(const FString& File)
{
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *File)) return FString();
    const FBlake3Hash Hash = FBlake3::HashBuffer(Bytes.GetData(), uint64(Bytes.Num()));
    return BytesToHexLower(Hash.GetBytes(), sizeof(FBlake3Hash::ByteArray));
}
FString ContentDir()
{
    FString Content = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()).Replace(TEXT("\\"), TEXT("/"));
    if (!Content.EndsWith(TEXT("/"))) Content += TEXT("/");
    return Content;
}
FString PackageFile(const FString& Package, const FString& Extension)
{
    return FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Package, Extension));
}
/** A file changed for one check and restored byte for byte afterwards. */
struct FChanged
{
    FString File;
    TArray<uint8> Original;
    bool bHad = false;
    explicit FChanged(const FString& InFile) : File(InFile) { bHad = FFileHelper::LoadFileToArray(Original, *File); }
    bool Append(const TArray<uint8>& Extra) const
    {
        TArray<uint8> Bytes = Original;
        Bytes.Append(Extra);
        return bHad && FFileHelper::SaveArrayToFile(Bytes, *File);
    }
    bool Write(const FString& Text) const { return bHad && FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM); }
    bool Restore() const
    {
        TArray<uint8> Now;
        return bHad && FFileHelper::SaveArrayToFile(Original, *File) && FFileHelper::LoadFileToArray(Now, *File) && Now == Original;
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLevelManifestTest, "UnrealCitizen.Prepare.LevelManifest", Flags)
bool FSCLevelManifestTest::RunTest(const FString&)
{
    // Two levels and the asset they share, under a fixture root of their own; each level's loose audio as prep stages it
    // (SCAudio/<level>/Packages/<package>/audio.json and audio_interiors.json, an impulse response under Audio/ir).
    const FString Root = TEXT("/Game/SC/Tests/F10Manifest");
    const FString Shared = Root + TEXT("/Shared/SM_F10Shared");
    const FString Levels[2] = {Root + TEXT("/Maps/F10ManifestFixtureA"), Root + TEXT("/Maps/F10ManifestFixtureB")};
    const FString Content = ContentDir();
    IFileManager& Files = IFileManager::Get();
    auto Clean = [&] {
        if (GEditor) GEditor->NewMap(false); // neither fixture level stays the editor world
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
        TArray<FString> Removed = {PackageFile(Levels[0], FPackageName::GetMapPackageExtension()), PackageFile(Levels[1], FPackageName::GetMapPackageExtension()),
                                   PackageFile(Shared, FPackageName::GetAssetPackageExtension())};
        for (const FString& F : Removed) Files.Delete(*F, false, true, true);
        Files.DeleteDirectory(*FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Root + TEXT("/"))), false, true);
        for (const FString& Level : Levels) Files.DeleteDirectory(*(Content + TEXT("SCAudio/") + FPackageName::GetShortName(Level)), false, true);
        IAssetRegistry::GetChecked().ScanModifiedAssetFiles(Removed);
    };
    Clean();
    ON_SCOPE_EXIT { Clean(); };

    // The shared asset: a copy of the engine's cube saved under the fixture root.
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("the engine cube"), Cube)) return false;
    UPackage* SharedPackage = CreatePackage(*Shared);
    UStaticMesh* Mesh = DuplicateObject<UStaticMesh>(Cube, SharedPackage, *FPackageName::GetShortName(Shared));
    Mesh->SetFlags(RF_Public | RF_Standalone);
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    Args.SaveFlags = SAVE_NoError;
    if (!TestTrue(TEXT("the shared asset saved"), UPackage::Save(SharedPackage, Mesh, *PackageFile(Shared, FPackageName::GetAssetPackageExtension()), Args).Result ==
                                                    ESavePackageResult::Success))
        return false;
    ULevelEditorSubsystem* LevelEditor = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>();
    TArray<FString> Loose[2];
    for (int32 I = 0; I < 2; ++I)
    {
        if (!TestTrue(TEXT("a new level ") + Levels[I], LevelEditor->NewLevel(Levels[I], false))) return false;
        UWorld* World = GEditor->GetEditorWorldContext().World();
        AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>();
        Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
        if (!TestTrue(TEXT("saved ") + Levels[I], LevelEditor->SaveCurrentLevel())) return false;
        const FString Audio = TEXT("SCAudio/") + FPackageName::GetShortName(Levels[I]);
        // Each level's own loose files (their texts differ per level), named relative to Content/.
        Loose[I] = {Audio + TEXT("/Audio/ir/1001.f32"), Audio + TEXT("/Packages/P 0/audio.json"), Audio + TEXT("/Packages/P 0/audio_interiors.json")};
        TestTrue(TEXT("loose files"), FFileHelper::SaveStringToFile(FString::Printf(TEXT("ir %d"), I), *(Content + Loose[I][0])) &&
                                          FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"level\": %d}"), I), *(Content + Loose[I][1])) &&
                                          FFileHelper::SaveStringToFile(TEXT("{\"version\":1,\"interiors\":[]}"), *(Content + Loose[I][2])));
    }
    GEditor->NewMap(false);
    // Both manifests enumerated by hand: the level, then the shared asset (sorted by package name: Maps before Shared),
    // then the level's loose files (sorted by path: Audio before Packages, "audio.json" before "audio_interiors.json"),
    // each "<name> <BLAKE3>\n".
    for (int32 I = 0; I < 2; ++I)
    {
        FString Expected;
        Expected += Levels[I] + TEXT(" ") + HashOf(PackageFile(Levels[I], FPackageName::GetMapPackageExtension())) + TEXT("\n");
        Expected += Shared + TEXT(" ") + HashOf(PackageFile(Shared, FPackageName::GetAssetPackageExtension())) + TEXT("\n");
        Expected += Loose[I][0] + TEXT(" ") + HashOf(Content + Loose[I][0]) + TEXT("\n");
        Expected += Loose[I][1] + TEXT(" ") + HashOf(Content + Loose[I][1]) + TEXT("\n");
        Expected += Loose[I][2] + TEXT(" ") + HashOf(Content + Loose[I][2]) + TEXT("\n");
        FString Manifest, Digest, Error;
        TestTrue(TEXT("the manifest of ") + Levels[I] + TEXT(": ") + Error, SCPrepareDeep::LevelManifest(Levels[I], Manifest, Error));
        TestEqual(TEXT("the manifest of ") + Levels[I] + TEXT(", byte for byte"), Manifest, Expected);
        const FTCHARToUTF8 Utf8(*Expected);
        TestTrue(TEXT("... UTF-8, no byte-order mark, LF ended"), Utf8.Length() > 0 && uint8(Utf8.Get()[0]) != 0xEF && Expected.EndsWith(TEXT("\n")) &&
                                                                       !Expected.Contains(TEXT("\r")));
        TestTrue(TEXT("the digest is the manifest's BLAKE3: ") + Error, SCPrepareDeep::LevelDigest(Levels[I], Digest, Error));
        TestEqual(TEXT("... of these bytes"), Digest,
                  BytesToHexLower(FBlake3::HashBuffer(Utf8.Get(), uint64(Utf8.Length())).GetBytes(), sizeof(FBlake3Hash::ByteArray)));
        AddInfo(FString::Printf(TEXT("F10_MANIFEST %s digest=%s\n%s"), *Levels[I], *Digest, *Manifest));
    }
    // A changed shared asset changes both digests; a changed loose file only its level's.
    FString Before[2], After[2], Error;
    for (int32 I = 0; I < 2; ++I) SCPrepareDeep::LevelDigest(Levels[I], Before[I], Error);
    {
        const FChanged Asset(PackageFile(Shared, FPackageName::GetAssetPackageExtension()));
        Asset.Append({0});
        for (int32 I = 0; I < 2; ++I) SCPrepareDeep::LevelDigest(Levels[I], After[I], Error);
        TestTrue(TEXT("a replaced shared asset changes both levels' digests"), After[0] != Before[0] && After[1] != Before[1]);
        Asset.Restore();
    }
    {
        const FChanged Ir(Content + Loose[0][0]);
        Ir.Append({'x'});
        for (int32 I = 0; I < 2; ++I) SCPrepareDeep::LevelDigest(Levels[I], After[I], Error);
        TestTrue(TEXT("a changed impulse response changes its level's digest only"), After[0] != Before[0] && After[1] == Before[1]);
        Ir.Restore();
    }
    for (int32 I = 0; I < 2; ++I) SCPrepareDeep::LevelDigest(Levels[I], After[I], Error);
    TestTrue(TEXT("restored, the digests return"), After[0] == Before[0] && After[1] == Before[1]);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDeepPaintTest, "UnrealCitizen.Prepare.DeepPaint", Flags)
bool FSCDeepPaintTest::RunTest(const FString&)
{
    FUCScenario Source;
    FString Error;
    TestTrue(TEXT("a definition with a named skin: ") + Error,
             FUCScenario::Parse(TEXT("t"), TEXT("{\"name\": \"t\", \"vehicle\": \"CRUS_Starlifter_C2\", \"skin\": \"Pirate\", \"player\": {\"camera\": \"orbit\"}}"), FString(), Source, Error));
    FUCPrepared Record;
    Record.Scenario = TEXT("t");
    FUCPrepared::FVehicleEntry& V = Record.Vehicles.AddDefaulted_GetRef();
    V.Record = TEXT("CRUS_Starlifter_C2");
    V.PaintKey = TEXT("pirate_key");
    V.Level = FUCPrepared::VehicleLevelPath(V.Record, V.PaintKey);
    // The selector resolves to the recorded key: no problem; to another valid paint's key: refused (the shallow check binds
    // level and key only, so a coordinated substitution reaches this check).
    FString Resolved = TEXT("pirate_key");
    int32 Asked = 0;
    auto Resolver = [&](const FString& Class, const FString& Skin, FString& Key, FString& Why) {
        ++Asked;
        TestEqual(TEXT("the resolver is asked for the scenario vehicle's class"), Class, FString(TEXT("CRUS_Starlifter_C2")));
        TestEqual(TEXT("... and its skin"), Skin, FString(TEXT("Pirate")));
        Key = Resolved;
        return true;
    };
    TestEqual(TEXT("the recorded paint"), SCPrepareDeep::PaintProblem(Record, Source, Resolver), FString());
    V.PaintKey = TEXT("stealth_key");
    V.Level = FUCPrepared::VehicleLevelPath(V.Record, V.PaintKey);
    const FString Why = SCPrepareDeep::PaintProblem(Record, Source, Resolver);
    TestTrue(TEXT("another valid paint, key and level changed together, is refused: ") + Why, Why.Contains(TEXT("stealth_key")) && Why.Contains(TEXT("pirate_key")));
    auto Failing = [](const FString&, const FString&, FString&, FString& Out) {
        Out = TEXT("no package");
        return false;
    };
    TestFalse(TEXT("a skin that does not resolve is a problem"), SCPrepareDeep::PaintProblem(Record, Source, Failing).IsEmpty());
    // The default paint asks nothing (its key must be empty: the shallow check's).
    FUCScenario Default;
    FUCScenario::Parse(TEXT("t"), TEXT("{\"name\": \"t\", \"vehicle\": \"CRUS_Starlifter_C2\", \"skin\": \"default\"}"), FString(), Default, Error);
    Asked = 0;
    TestEqual(TEXT("a default skin is not resolved"), SCPrepareDeep::PaintProblem(Record, Default, Resolver), FString());
    TestEqual(TEXT("... the resolver not asked"), Asked, 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDeepRefusalsTest, "UnrealCitizen.Prepare.DeepRefusals", Flags)
bool FSCDeepRefusalsTest::RunTest(const FString&)
{
    FString Id = TEXT("golem_showcase");
    FParse::Value(FCommandLine::Get(), TEXT("UCDeepScenario="), Id);
    // The writer prep ran (-SimPackCli=<exe> when the record was prepared with an explicit one), else the built target.
    FString Writer = FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("target/debug/scviewer.exe"));
    if (FString Cli; FParse::Value(FCommandLine::Get(), TEXT("SimPackCli="), Cli) && !Cli.IsEmpty()) Writer = FPaths::ConvertRelativePathToFull(Cli);
    FUCScenario Source;
    FUCPrepared Record;
    FString Error;
    if (!FUCScenario::Load(Id, Source, Error) || !FUCPrepared::Load(Id, Record, Error) || !FPaths::FileExists(Writer))
    {
        AddWarning(FString::Printf(TEXT("UCDEEP skipped: %s not prepared or no %s (%s)"), *Id, *Writer, *Error));
        return true;
    }
    // The archive's build is the record's own (this test changes files, not the archive; the build comparison has its own
    // case below). The paint resolver answers the recorded key (DeepPaint covers that check).
    const FString Build = Record.ProvenanceArchive;
    auto Resolver = [&Record](const FString&, const FString&, FString& Key, FString&) {
        Key = Record.Vehicles.IsEmpty() ? FString() : Record.Vehicles[0].PaintKey;
        return true;
    };
    const FString RecordFile = FUCPrepared::File(Id);
    auto Deep = [&](const FUCPrepared& R, const FString& File = FString(), const FString& WithBuild = FString()) {
        return SCPrepareDeep::Problem(R, Source, File.IsEmpty() ? RecordFile : File, WithBuild.IsEmpty() ? Build : WithBuild, Writer, Resolver);
    };
    const FString Baseline = Deep(Record);
    if (!TestEqual(TEXT("the prepared record passes its deep check first"), Baseline, FString())) return false;
    // Each case: what is changed, what the refusal must say.
    auto Refused = [this](const FString& Case, const FString& Why, const FString& Says) {
        AddInfo(FString::Printf(TEXT("UCDEEP %s: %s"), *Case, Why.IsEmpty() ? TEXT("(accepted)") : *Why));
        TestTrue(Case + TEXT(" is refused, saying \"") + Says + TEXT("\": ") + Why, !Why.IsEmpty() && Why.Contains(Says));
    };
    // The vehicle level and an asset of its own (not loaded by this test: the deep check loads environment levels only).
    const FString Vehicle = Record.VehicleLevel;
    FString Manifest;
    SCPrepareDeep::LevelManifest(Vehicle, Manifest, Error);
    TArray<FString> Lines;
    Manifest.ParseIntoArrayLines(Lines);
    FString Asset;
    for (const FString& Line : Lines)
    {
        const FString Name = Line.Left(Line.Find(TEXT(" ")));
        if (Name != Vehicle && Name.StartsWith(TEXT("/Game/SC/Ships/")) && FPackageName::DoesPackageExist(Name))
        {
            Asset = Name;
            break;
        }
    }
    {
        const FChanged Level(PackageFile(Vehicle, FPackageName::GetMapPackageExtension()));
        Level.Append({0, 0, 0, 0});
        Refused(TEXT("a replaced level"), Deep(Record), TEXT("changed since it was prepared"));
        TestTrue(TEXT("restored"), Level.Restore());
    }
    if (TestFalse(TEXT("the vehicle level uses an asset of its own"), Asset.IsEmpty()))
    {
        FString File;
        FPackageName::DoesPackageExist(Asset, &File);
        const FChanged Changed(FPaths::ConvertRelativePathToFull(File));
        Changed.Append({0, 0, 0, 0});
        Refused(TEXT("a replaced asset (") + Asset + TEXT(")"), Deep(Record), TEXT("changed since it was prepared"));
        TestTrue(TEXT("restored"), Changed.Restore());
    }
    {
        // A loose audio file only (the level's own audio.json).
        TArray<FString> Found;
        IFileManager::Get().FindFilesRecursive(Found, *(ContentDir() + TEXT("SCAudio/") + FPackageName::GetShortName(Vehicle)), TEXT("audio.json"), true, false);
        if (TestTrue(TEXT("the vehicle level has a staged audio.json"), !Found.IsEmpty()))
        {
            const FChanged Audio(Found[0]);
            Audio.Append({'\n'});
            Refused(TEXT("a changed loose audio file only"), Deep(Record), TEXT("changed since it was prepared"));
            TestTrue(TEXT("restored"), Audio.Restore());
        }
    }
    {
        // The stamp's second line (the archive build) edited, nothing else.
        const FChanged Stamp(FUCPrepared::StampFile(Vehicle));
        FString Text;
        FFileHelper::LoadFileToString(Text, *Stamp.File);
        TArray<FString> StampLines;
        Text.ParseIntoArrayLines(StampLines, false);
        if (TestTrue(TEXT("a complete stamp"), StampLines.Num() >= 3))
        {
            StampLines[1] = TEXT("00000000-0000-0000-0000-000000000000");
            Stamp.Write(FString::Join(StampLines, TEXT("\n")) + TEXT("\n"));
            Refused(TEXT("a stamp from another archive build (line 2 edited)"), Deep(Record), TEXT("was prepared from archive build 00000000"));
            TestTrue(TEXT("restored"), Stamp.Restore());
        }
    }
    Refused(TEXT("a record from another archive build"), Deep(Record, FString(), TEXT("another-build")), TEXT("the installed archive is another-build"));
    {
        FUCPrepared R = Record;
        if (TestTrue(TEXT("an environment"), !R.Environments.IsEmpty()))
        {
            R.Environments[0].TranslationCm.Z += 1.0;
            Refused(TEXT("level_from_authored.translation_cm alone changed"), Deep(R), TEXT("records level_from_authored"));
            R = Record;
            R.Environments[0].ShipBay += TEXT("_other");
            Refused(TEXT("ship_bay alone changed"), Deep(R), TEXT("records the ship bay"));
        }
    }
    {
        // A pack file replaced (another valid pack in its place, its recorded digest unchanged).
        const FString Content = ContentDir();
        const FChanged Pack(Content + Record.Vehicles[0].Pack);
        TArray<uint8> Other;
        if (TestTrue(TEXT("an environment pack to substitute"), !Record.Environments.IsEmpty() &&
                                                                    FFileHelper::LoadFileToArray(Other, *(Content + Record.Environments[0].Pack))))
        {
            FFileHelper::SaveArrayToFile(Other, *Pack.File);
            Refused(TEXT("a pack file replaced after prep"), Deep(Record), TEXT("scenario-verify refuses"));
            TestTrue(TEXT("restored"), Pack.Restore());
        }
    }
    {
        // WP-F8 §3.5: the actor pack, in every record (this one's world or not), and the bundle's last input. Without it the
        // shallow check refuses; its file replaced (the recorded digest unchanged), scenario-verify does.
        FUCPrepared R = Record;
        R.Actor.Reset();
        if (R.Bundle) R.Bundle->Inputs = R.BundleInputs();
        Refused(TEXT("no actor pack in the record"), Deep(R), TEXT("no actor pack"));
        if (TestTrue(TEXT("the record has its actor pack and a bundle ending with its digest"),
                     Record.Actor.IsSet() && Record.Bundle.IsSet() && !Record.Bundle->Inputs.IsEmpty() && Record.Bundle->Inputs.Last() == Record.Actor->PackDigest))
        {
            const FString Content = ContentDir();
            const FChanged Pack(Content + Record.Actor->Pack);
            TArray<uint8> Other;
            if (TestTrue(TEXT("a vehicle pack to substitute"), FFileHelper::LoadFileToArray(Other, *(Content + Record.Vehicles[0].Pack))))
            {
                FFileHelper::SaveArrayToFile(Other, *Pack.File);
                Refused(TEXT("the actor pack replaced after prep"), Deep(Record), TEXT("scenario-verify refuses"));
            }
            TestTrue(TEXT("restored"), Pack.Restore());
        }
    }
    {
        // WP-F8 §3.5 (review round 3, Astra finding 12): the configured ActorClass changed after prep. The record and its
        // packs are unchanged, but its actor section is another class's: scenario-verify refuses it (restored after).
        FString Configured;
        if (TestTrue(TEXT("an ActorClass is configured"), GConfig->GetString(TEXT("UnrealCitizen.Prepare"), TEXT("ActorClass"), Configured, GGameIni)))
        {
            ON_SCOPE_EXIT { GConfig->SetString(TEXT("UnrealCitizen.Prepare"), TEXT("ActorClass"), *Configured, GGameIni); };
            GConfig->SetString(TEXT("UnrealCitizen.Prepare"), TEXT("ActorClass"), TEXT("UCTestOtherClass"), GGameIni);
            Refused(TEXT("the configured ActorClass changed after prep"), Deep(Record), TEXT("is not the configured ActorClass UCTestOtherClass"));
        }
        TestEqual(TEXT("the configured ActorClass restored"), Deep(Record), FString());
    }
    {
        // A whole record copied from another scenario with a byte-identical definition: its embedded id is the other's.
        FUCPrepared Other = Record;
        Other.Scenario = Id + TEXT("_twin");
        const FString Copy = RecordFile + TEXT(".f10test");
        FFileHelper::SaveStringToFile(Other.ToJson(), *Copy, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        ON_SCOPE_EXIT { IFileManager::Get().Delete(*Copy, false, true, true); };
        FUCPrepared Loaded;
        FString Why;
        TestFalse(TEXT("another scenario's record is refused by the shallow load"), FUCPrepared::LoadFrom(Id, Copy, Loaded, Why));
        Refused(TEXT("another scenario's record, shallow load"), Why, TEXT("is the record of scenario ") + Other.Scenario);
        FString Out;
        double Seconds = 0;
        const bool bVerified = SCPrepareDeep::RunWriter(Writer, FString::Printf(TEXT("scenario-verify --scenario %s --record \"%s\""), *Id, *Copy), Out, Seconds, Why);
        TestFalse(TEXT("... and by scenario-verify --scenario ") + Id, bVerified);
        AddInfo(TEXT("UCDEEP scenario-verify on the copy: ") + SCPrepareDeep::LastLine(Out));
    }
    if (Record.World)
    {
        // The route file changed (one byte appended).
        const FChanged Route(FPaths::ConvertRelativePathToFull(FUCScenario::WorldFile(Source.World)));
        Route.Append({'\n'});
        Refused(TEXT("a changed route file"), Deep(Record), TEXT("changed since it was prepared"));
        TestTrue(TEXT("restored"), Route.Restore());
        // The world section renamed (the route file unchanged): in the world pack and in the bundle, where it is the first
        // section, one character of its id changed in place (same layout), both trailers recomputed, the record's world,
        // bundle and input digests updated: everything but the route-name binding agrees (§4). Guarded on the world (the
        // enclosing block), not on the bundle: every record has one from WP-F8 PR 1 (§3.5, finding r10-12).
        if (TestTrue(TEXT("the record has a bundle (every record has one, WP-F8 §3.5)"), Record.Bundle.IsSet()))
        {
            FString RouteJson, RouteName;
            TSharedPtr<FJsonObject> RouteObject;
            FFileHelper::LoadFileToString(RouteJson, *Route.File);
            if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RouteJson), RouteObject) && RouteObject) RouteObject->TryGetStringField(TEXT("name"), RouteName);
            const FString Content = ContentDir();
            const FChanged WorldPack(Content + Record.World->Pack), BundlePack(Content + Record.Bundle->Pack);
            // magic (8) | section count u64 | kind u32 | schema u32 | id: u64 length, bytes | ... | BLAKE3 trailer (32).
            auto Rename = [&](const FChanged& F, FString& Digest) {
                TArray<uint8> B = F.Original;
                const FTCHARToUTF8 Name(*RouteName);
                if (RouteName.IsEmpty() || B.Num() < 32 + Name.Length() + 32) return false;
                uint32 Kind = 0;
                uint64 Length = 0;
                FMemory::Memcpy(&Kind, B.GetData() + 16, 4);
                FMemory::Memcpy(&Length, B.GetData() + 24, 8);
                if (Kind != 4 || Length != uint64(Name.Length()) || FMemory::Memcmp(B.GetData() + 32, Name.Get(), Name.Length()) != 0) return false;
                B[32] = B[32] == 'x' ? 'y' : 'x';
                const FBlake3Hash Hash = FBlake3::HashBuffer(B.GetData(), uint64(B.Num() - 32));
                FMemory::Memcpy(B.GetData() + B.Num() - 32, Hash.GetBytes(), 32);
                Digest = BytesToHexLower(Hash.GetBytes(), sizeof(FBlake3Hash::ByteArray));
                return FFileHelper::SaveArrayToFile(B, *F.File);
            };
            FUCPrepared R = Record;
            if (TestTrue(TEXT("the world section renamed in the world pack and the bundle (route name ") + RouteName + TEXT(")"),
                         Rename(WorldPack, R.World->PackDigest) && Rename(BundlePack, R.Bundle->Digest)))
            {
                // The inputs from the record's one rule (the world's digest first), never indexed here.
                R.Bundle->Inputs = R.BundleInputs();
                const FString Copy = RecordFile + TEXT(".f10test");
                FFileHelper::SaveStringToFile(R.ToJson(), *Copy, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                ON_SCOPE_EXIT { IFileManager::Get().Delete(*Copy, false, true, true); };
                Refused(TEXT("the world section renamed, its digests recorded"), Deep(R, Copy), TEXT("the route's name is \"") + RouteName + TEXT("\""));
            }
            TestTrue(TEXT("restored"), WorldPack.Restore() && BundlePack.Restore());
        }
        // A placement moved to another environment with its index and pad mount (consistent in the record, wrong against
        // the world): the shallow check accepts it, scenario-verify refuses it.
        for (int32 P = 0; P < Record.Placements.Num(); ++P)
        {
            const FUCPrepared::FPlacementEntry& Was = Record.Placements[P];
            const int32 To = (Was.EnvironmentIndex + 1) % Record.Environments.Num();
            if (Was.bPilot || To == Was.EnvironmentIndex) continue;
            FUCPrepared R = Record;
            FUCPrepared::FPlacementEntry& Moved = R.Placements[P];
            Moved.EnvironmentIndex = To;
            Moved.Environment = R.Environments[To].Source;
            Moved.Pad = FString::Printf(TEXT("interior/9:moved/%s"), *Moved.LandingArea);
            TestEqual(TEXT("the moved placement passes the shallow check"), R.Problem(&Source), FString());
            const FString Copy = RecordFile + TEXT(".f10test");
            FFileHelper::SaveStringToFile(R.ToJson(), *Copy, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            Refused(FString::Printf(TEXT("placements[%d] moved to environments[%d] with its pad mount"), P, To), Deep(R, Copy), TEXT("scenario-verify refuses"));
            IFileManager::Get().Delete(*Copy, false, true, true);
            break;
        }
        // A vehicle entry pointing at another ship's level (its digest key removed).
        if (Record.Vehicles.Num() > 1)
        {
            FUCPrepared R = Record;
            R.LevelDigests.Remove(R.Vehicles[1].Level);
            R.Vehicles[1].Level = R.Vehicles[0].Level;
            Refused(TEXT("vehicles[1] pointing at vehicles[0]'s level"), Deep(R), TEXT("names ") + R.Vehicles[0].Level);
        }
    }
    if (Record.TerrainLevel && Source.TerrainMesh && Record.Bundle)
    {
        // WP-F10 PR 2 (§4, §8): the terrain level's stamp records the glb it imported, the bundle, the frame, texels and the
        // writer; each edited alone (one stamp line) makes the level stale.
        const FChanged Stamp(FUCPrepared::StampFile(Record.TerrainLevel->Level));
        FString Text;
        FFileHelper::LoadFileToString(Text, *Stamp.File);
        TArray<FString> StampLines;
        Text.ParseIntoArrayLines(StampLines, false);
        auto WithLine = [&](const FString& Key, const FString& Value) {
            TArray<FString> Changed = StampLines;
            int32 Found = 0;
            for (FString& Line : Changed)
                if (Line.StartsWith(Key + TEXT("=")))
                {
                    Line = Key + TEXT("=") + Value;
                    ++Found;
                }
            return Found == 1 && Stamp.Write(FString::Join(Changed, TEXT("\n")) + TEXT("\n"));
        };
        TArray<FUCScenario::FFrameSegment> Body = Record.TerrainLevel->Frame;
        Body.Pop();
        const FString Other = FString::ChrN(64, TEXT('0'));
        const TPair<FString, FString> StampEdits[] = {
            {TEXT("texels"), FString::FromInt(Source.TerrainMesh->Texels / 2)}, // a change of texels on the same archive
            {TEXT("writer"), Other},                                            // a changed mesh writer, identical inputs
            {TEXT("mesh"), Other},                                              // another glb imported
            {TEXT("bundle"), Other},                                            // another bundle
            {TEXT("frame"), FUCScenario::FrameJson(Body)},                      // another frame
        };
        for (const auto& [Key, Value] : StampEdits)
        {
            if (!TestTrue(TEXT("the terrain stamp's ") + Key + TEXT(" line edited"), WithLine(Key, Value))) continue;
            Refused(TEXT("the terrain stamp's ") + Key + TEXT(" alone"), Deep(Record), TEXT("was made from"));
            TestTrue(TEXT("restored"), Stamp.Restore());
        }
        // A substituted terrain_level.frame (the body's), the rest unchanged: refused by the record's own check.
        {
            FUCPrepared R = Record;
            R.TerrainLevel->Frame = Body;
            Refused(TEXT("a substituted terrain_level.frame"), Deep(R), TEXT("names the terrain frame"));
        }
        // Another texels in the definition: the record is refused (its definition changed, and its level is another's).
        {
            const FChanged Definition(FPaths::Combine(FUCScenario::Directory(), Id + TEXT(".json")));
            FString Json;
            FFileHelper::LoadFileToString(Json, *Definition.File);
            const FString Was = FString::Printf(TEXT("\"texels\": %d"), Source.TerrainMesh->Texels);
            if (TestTrue(TEXT("the definition names its texels as ") + Was, Json.Contains(Was)))
            {
                Definition.Write(Json.Replace(*Was, *FString::Printf(TEXT("\"texels\": %d"), Source.TerrainMesh->Texels / 2)));
                FUCScenario Changed;
                FString Why;
                if (TestTrue(TEXT("the changed definition loads: ") + Why, FUCScenario::Load(Id, Changed, Why)))
                    Refused(TEXT("another texels in the definition"),
                            SCPrepareDeep::Problem(Record, Changed, RecordFile, Build, Writer, Resolver), TEXT("changed since it was prepared"));
                TestTrue(TEXT("restored"), Definition.Restore());
            }
        }
        // A rebuilt writer (a copy with one byte appended: it still runs, its BLAKE3 differs): refused before any child runs,
        // so nothing is regenerated by it.
        {
            const FString Rebuilt = FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("out/f10pr2/tests/scviewer-rebuilt.exe"));
            TArray<uint8> Bytes;
            FFileHelper::LoadFileToArray(Bytes, *Writer);
            Bytes.Add(0);
            if (TestTrue(TEXT("a rebuilt writer written"), FFileHelper::SaveArrayToFile(Bytes, *Rebuilt)))
            {
                struct FCapture : FOutputDevice
                {
                    TArray<FString> Lines;
                    void Serialize(const TCHAR* V, ELogVerbosity::Type, const FName&) override { Lines.Add(V); }
                } Capture;
                GLog->AddOutputDevice(&Capture);
                const FString Why = SCPrepareDeep::Problem(Record, Source, RecordFile, Build, Rebuilt, Resolver);
                GLog->RemoveOutputDevice(&Capture);
                Refused(TEXT("a rebuilt writer"), Why, TEXT("the writer changed"));
                const int32 Ran = Capture.Lines.FilterByPredicate([](const FString& L) { return L.Contains(TEXT("SC_PREPARE writer ")); }).Num();
                TestEqual(TEXT("... and it ran nothing (no terrain-mesh, no scenario-verify)"), Ran, 0);
                IFileManager::Get().Delete(*Rebuilt, false, true, true);
            }
        }
        // Input identity: a bundle with only a vehicle section changed (made by the ignored Rust test
        // phase1_bundle_with_a_vehicle_section_changed into out/f10pr2/vehicle-change/): the glb regenerates byte-identical,
        // and the old terrain stamp is refused for its bundle digest. The record's digests follow the new packs.
        const FString ChangeDir = FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("out/f10pr2/vehicle-change"));
        int32 Changed = INDEX_NONE;
        for (int32 V = 0; V < Record.Vehicles.Num(); ++V)
            if (FPaths::FileExists(FPaths::Combine(ChangeDir, FString::Printf(TEXT("vehicle-%d.ucpack"), V)))) Changed = V;
        if (Changed == INDEX_NONE || !FPaths::FileExists(FPaths::Combine(ChangeDir, TEXT("bundle.ucpack"))))
        {
            AddWarning(TEXT("UCDEEP the vehicle-change input-identity case skipped: no packs in ") + ChangeDir);
        }
        else
        {
            const FString Content = ContentDir();
            const FChanged VehiclePack(Content + Record.Vehicles[Changed].Pack), BundlePack(Content + Record.Bundle->Pack);
            FUCPrepared R = Record;
            FString Why;
            TArray<uint8> NewVehicle, NewBundle;
            const bool bRead = FFileHelper::LoadFileToArray(NewVehicle, *FPaths::Combine(ChangeDir, FString::Printf(TEXT("vehicle-%d.ucpack"), Changed))) &&
                               FFileHelper::LoadFileToArray(NewBundle, *FPaths::Combine(ChangeDir, TEXT("bundle.ucpack"))) &&
                               FFileHelper::SaveArrayToFile(NewVehicle, *VehiclePack.File) && FFileHelper::SaveArrayToFile(NewBundle, *BundlePack.File) &&
                               FUCPrepared::SimPackDigest(VehiclePack.File, R.Vehicles[Changed].PackDigest, Why) &&
                               FUCPrepared::SimPackDigest(BundlePack.File, R.Bundle->Digest, Why);
            if (TestTrue(TEXT("the vehicle-change packs in place: ") + Why, bRead && R.Bundle->Digest != Record.Bundle->Digest))
            {
                // The inputs from the record's one rule ([world] + environments + vehicles + actor; WP-F8 §3.5): the changed
                // vehicle's digest at its place whether or not there is a world, the actor's still last.
                R.Bundle->Inputs = R.BundleInputs();
                if (Changed == 0) R.VehiclePackDigest = R.Vehicles[0].PackDigest;
                const FString Copy = RecordFile + TEXT(".f10test");
                FFileHelper::SaveStringToFile(R.ToJson(), *Copy, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                ON_SCOPE_EXIT { IFileManager::Get().Delete(*Copy, false, true, true); };
                FString Digest, Read, Last;
                const FString Glb = FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("out/f10pr2/tests/vehicle-change.glb"));
                TestTrue(TEXT("the glb from the changed bundle: ") + Why,
                         SCPrepareTerrain::WriteMesh(Writer, BundlePack.File, Record.TerrainLevel->Frame, Source.TerrainMesh->Texels, Glb, Digest, Read, Last, Why));
                AddInfo(FString::Printf(TEXT("UCDEEP vehicle change: bundle %s -> %s, glb %s (recorded %s)"), *Record.Bundle->Digest, *R.Bundle->Digest, *Digest,
                                        *Record.TerrainLevel->MeshDigest));
                TestEqual(TEXT("... is byte-identical to the recorded one"), Digest, Record.TerrainLevel->MeshDigest);
                TestEqual(TEXT("... read from the changed bundle"), Read, R.Bundle->Digest);
                Refused(TEXT("the old terrain stamp with a bundle whose vehicle section changed"), Deep(R, Copy), TEXT("was made from the bundle"));
            }
            TestTrue(TEXT("restored"), VehiclePack.Restore() && BundlePack.Restore());
        }
    }
    TestEqual(TEXT("every file restored: the record passes again"), Deep(Record), FString());
    return true;
}

/** Astra r3 of PR #107, finding 18: the start seat's role is the indexed child's (`child/<i>`), not that of every instance
 *  sharing its entity and attachment — two instances of one seat entity at one bone, the first crew, the second a driver:
 *  `child/1` is a pilot seat, `child/0` is not, and an index past the children or at another entity names no seat. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCStartSeatIndexTest, "UnrealCitizen.Prepare.StartSeatIndex", Flags)
bool FSCStartSeatIndexTest::RunTest(const FString&)
{
    auto Seat = [](ESCSeatRole Role) {
        FSCSceneInstance I;
        I.EntityName = TEXT("TEST_Seat");
        FSCSeatDefinition S;
        S.Role = Role;
        S.Attachment = FName(TEXT("pos_sit"));
        I.Seat = S;
        return I;
    };
    const TArray<FSCSceneInstance> Children = {Seat(ESCSeatRole::Crew), Seat(ESCSeatRole::Driver)};
    bool bNoSeat = false;
    TestEqual(TEXT("child/1, the driver instance"), SCPrepareDeep::IndexedSeatProblem(Children, 1, TEXT("TEST_Seat"), TEXT("pos_sit"), bNoSeat), FString());
    TestTrue(TEXT("child/0, the crew instance"), SCPrepareDeep::IndexedSeatProblem(Children, 0, TEXT("TEST_Seat"), TEXT("pos_sit"), bNoSeat).Contains(TEXT("role crew")) && !bNoSeat);
    TestTrue(TEXT("past the children"), !SCPrepareDeep::IndexedSeatProblem(Children, 2, TEXT("TEST_Seat"), TEXT("pos_sit"), bNoSeat).IsEmpty() && bNoSeat);
    TestTrue(TEXT("another entity"), !SCPrepareDeep::IndexedSeatProblem(Children, 1, TEXT("OTHER_Seat"), TEXT("pos_sit"), bNoSeat).IsEmpty() && bNoSeat);
    return true;
}

/** WP-V1: the shared pool outlives the levels, so a mesh whose unused slots hold no material must not be answered with one
 *  saved before, whose slots all hold one. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPoolTopologyTest, "UnrealCitizen.Prepare.PoolTopology", Flags)
bool FSCPoolTopologyTest::RunTest(const FString&)
{
    const UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("the engine cube"), Cube)) return false;
    UStaticMesh* Mesh = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
    const FString Plain = USCCookLibrary::PoolTopology(*Mesh);
    TestEqual(TEXT("the same mesh, the same key"), Plain, USCCookLibrary::PoolTopology(*Cube));
    FStaticMaterial Unused = Mesh->GetStaticMaterials()[0];
    Mesh->GetStaticMaterials().Add(Unused);
    TestEqual(TEXT("a slot that no section draws, with a material: as before"), USCCookLibrary::PoolTopology(*Mesh), Plain);
    Mesh->GetStaticMaterials().Last().MaterialInterface = nullptr;
    TestNotEqual(TEXT("without one: another mesh in the pool"), USCCookLibrary::PoolTopology(*Mesh), Plain);
    return true;
}

/** The holistic pipeline pass (PIPE-2, PIPE-3, PIPE-10), no archive: the prep package's options are the export defaults
 *  at full detail (scbridge-ffi and scviewer-core hold the Rust side equal); a writer child is given the run's cache
 *  directory; and a child's cache line becomes the SC_PREPARE_CHILD outcome with the reason of every miss, and a warning
 *  when it evicted or exceeds the cap. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPrepareCacheTest, "UnrealCitizen.Prepare.Cache", Flags)
bool FSCPrepareCacheTest::RunTest(const FString&)
{
    const FSCExportOptions Package = SCPrepareDeep::PackageOptions(), Defaults;
    TestTrue(TEXT("the prep package is the default export at LOD 0 and mip 0"),
             Package.Lod == 0 && Package.Mip == 0 && Package.MaterialMode == Defaults.MaterialMode && Package.Attachments == Defaults.Attachments &&
                 Package.Interior == Defaults.Interior && Package.Lights == Defaults.Lights && Package.Shields == Defaults.Shields &&
                 Package.Animations == Defaults.Animations && Package.DefaultPose == Defaults.DefaultPose);
    TestEqual(TEXT("textures"), Package.MaterialMode, uint32(FSCExportOptions::MaterialTextures));
    TestEqual(TEXT("lights"), Package.Lights, 1u);

    TestEqual(TEXT("the cache directory, quoted"), SCPrepareDeep::CacheArgsFor(TEXT("C:/a b/cache")), FString(TEXT("--cache \"C:/a b/cache\" ")));
    TestEqual(TEXT("a trailing backslash would escape the quote"), SCPrepareDeep::CacheArgsFor(TEXT("C:\\a\\cache\\")), FString(TEXT("--cache \"C:\\a\\cache\" ")));
    TestEqual(TEXT("no cache (-SCCacheDir=none): none for the children either"), SCPrepareDeep::CacheArgsFor(FString()), FString(TEXT("--no-cache ")));
    TestEqual(TEXT("a quote in the directory: no cache"), SCPrepareDeep::CacheArgsFor(TEXT("C:/a\"b")), FString(TEXT("--no-cache ")));

    FString Warning;
    TestEqual(TEXT("a hit"),
              SCPrepareDeep::ChildCacheOutcome(TEXT("cache: hit (812.0 ms) hits=2 misses=0 evicted_mb=0 cap_gb=40 cap_source=need over_cap_mb=0\n"), Warning),
              FString(TEXT("hit(hits=2,misses=0,evicted_mb=0)")));
    TestTrue(TEXT("nothing to warn about"), Warning.IsEmpty());
    TestEqual(TEXT("a miss says why, even when the last operation hit"),
              SCPrepareDeep::ChildCacheOutcome(TEXT("note\r\ncache: hit (61000.0 ms) hits=1 misses=1 evicted_mb=3730 cap_gb=20 cap_source=default over_cap_mb=0 "
                                                    "why=\"miss package DRAK_Golem: evicted (920 MB, 412 s ago, under a cap of 20 GiB)\"\r\n"),
                                               Warning),
              FString(TEXT("miss(hits=1,misses=1,evicted_mb=3730) why=\"miss package DRAK_Golem: evicted (920 MB, 412 s ago, under a cap of 20 GiB)\"")));
    TestEqual(TEXT("an eviction is warned about, with the cap and its source"), Warning,
              FString(TEXT("cache evicted_mb=3730 over_cap_mb=0 under a cap of 20 GiB (default)")));
    SCPrepareDeep::ChildCacheOutcome(TEXT("cache: miss (5.0 ms) hits=0 misses=1 evicted_mb=0 cap_gb=8 cap_source=override over_cap_mb=14000 why=\"miss index: absent\""), Warning);
    TestEqual(TEXT("pinned entries over the cap are warned about"), Warning, FString(TEXT("cache evicted_mb=0 over_cap_mb=14000 under a cap of 8 GiB (override)")));
    // A wait for the cache lock is said on lines of its own, which are not the outcome.
    TestEqual(TEXT("the lock lines are not the outcome"),
              SCPrepareDeep::ChildCacheOutcome(TEXT("cache: waiting for the cache lock at C:/x/.lock (another process is reading or writing the cache)\n"
                                                    "cache: got the cache lock after 31 s\ncache: hit (40000.0 ms) hits=1 misses=0 evicted_mb=0\n"),
                                               Warning),
              FString(TEXT("hit(hits=1,misses=0,evicted_mb=0)")));
    TestEqual(TEXT("the line of an older writer"), SCPrepareDeep::ChildCacheOutcome(TEXT("cache: miss (5.0 ms)"), Warning), FString(TEXT("miss")));
    TestEqual(TEXT("a child that reads no archive"), SCPrepareDeep::ChildCacheOutcome(TEXT("anything else"), Warning), FString(TEXT("none")));
    return true;
}
#endif
