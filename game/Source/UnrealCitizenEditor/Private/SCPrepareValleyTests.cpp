// WP-W6 (docs/work-packages/WP-W6-generated-valley.md, S3 to S5): the prep step's valley, on the synthetic kit and valley
// that the generator's own tests use (crates/uc-valley/tests/fixtures).
//   UnrealCitizen.Prepare.ValleyFiles   the two commands by a stand-in writer, what is refused of their files, a tile's posts
//                                       at the core's and the ring's edge, the level's stamp and the deep check of it
//   UnrealCitizen.Prepare.ValleyLevel   the level built, saved, unloaded and loaded again: the ground, the instances with
//                                       their floats, saved meshes and materials everywhere, and what a trace and a body hit
#if WITH_DEV_AUTOMATION_TESTS
#include "SCFootSurface.h"
#include "SCMeshImporter.h"
#include "SCPlantWind.h"
#include "SCPrepareDeep.h"
#include "SCPrepareValley.h"
#include "SCVehicle.h"
#include "AssetCompilingManager.h"
#include "UCScenario.h"
#include "Animation/TransformProviderData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "LevelEditorSubsystem.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectIterator.h"
#include "../../UnrealCitizen/Private/ValleyLoad/UCValleyData.h"

namespace
{
constexpr EAutomationTestFlags ValleyFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

FString Fixtures() { return FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("crates/uc-valley/tests/fixtures")); }
FString Scratch(const TCHAR* Name) { return FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("out/valley"), Name); }

/** The fixtures' files in a folder of their own; the core's height at each post is what Height makes of it, and valley.json
 *  names the changed file. */
bool CopyFiles(const FString& Folder, TFunctionRef<int32(int32 X, int32 Y)> Height, SCPrepareValley::FFiles& Out)
{
    IFileManager& Files = IFileManager::Get();
    Files.DeleteDirectory(*Folder, false, true);
    Out.KitFolder = Folder / TEXT("kit");
    Out.Folder = Folder;
    IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
    Files.MakeDirectory(*Folder, true);
    TArray<uint8> Bytes;
    FString Json, Old, New, Error;
    const FString Heights = Folder / TEXT("height_core.bin");
    if (!Platform.CopyDirectoryTree(*Out.KitFolder, *(Fixtures() / TEXT("kit_min")), true) || !Platform.CopyDirectoryTree(*Folder, *(Fixtures() / TEXT("valley_min")), true) ||
        !FFileHelper::LoadFileToArray(Bytes, *Heights) || Bytes.Num() != 129 * 129 * 4 || !SCPrepareDeep::FileDigest(Heights, Old, Error))
        return false;
    for (int32 I = 0; I < 129 * 129; ++I)
    {
        const int32 Value = Height(I % 129, I / 129);
        FMemory::Memcpy(Bytes.GetData() + I * 4, &Value, 4);
    }
    return FFileHelper::SaveArrayToFile(Bytes, *Heights) && SCPrepareDeep::FileDigest(Heights, New, Error) &&
           FFileHelper::LoadFileToString(Json, *(Folder / TEXT("valley.json"))) &&
           FFileHelper::SaveStringToFile(Json.Replace(*Old, *New), *(Folder / TEXT("valley.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
int32 Flat(int32, int32) { return 0; }
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPrepareValleyFilesTest, "UnrealCitizen.Prepare.ValleyFiles", ValleyFlags)
bool FSCPrepareValleyFilesTest::RunTest(const FString&)
{
    using namespace SCPrepareValley;
    IFileManager& Files = IFileManager::Get();
    const FString Id = TEXT("w6_stand_in"), Tools = Scratch(TEXT("w6_stand_in_tools")), Copy = Scratch(TEXT("w6_stand_in_copy"));
    const FString Level = TEXT("/Game/SC/Tests/W6Stamp/W6Stamp");
    const FString StampFile = FUCPrepared::StampFile(Level);
    ON_SCOPE_EXIT
    {
        for (const FString& Folder : {Tools, Copy, Scratch(*Id), FPaths::GetPath(StampFile)}) Files.DeleteDirectory(*Folder, false, true);
    };
    FString Error, KitDigest;
    if (!TestTrue(TEXT("the fixtures: ") + Error, SCPrepareDeep::FileDigest(Fixtures() / TEXT("kit_min/kit.json"), KitDigest, Error))) return false;

    // A writer that copies the fixtures to where it is told, and prints what the commands print.
    const auto Writer = [&](const TCHAR* Name, const FString& Digest, const TCHAR* Build) {
        const FString Exe = Tools / Name;
        FString From = Fixtures();
        FPaths::MakePlatformFilename(From);
        const FString Script = FString::Printf(TEXT("@echo off\r\nsetlocal\r\n>>\"%%~dp0calls.txt\" echo %%*\r\nset WHAT=\r\n:next\r\nif \"%%~1\"==\"\" goto done\r\n")
                                                   TEXT("if \"%%~1\"==\"kit\" set WHAT=kit\r\nif \"%%~1\"==\"valley\" set WHAT=valley\r\nset LAST=%%~f1\r\nshift\r\ngoto next\r\n:done\r\n")
                                                   TEXT("if \"%%WHAT%%\"==\"valley\" goto valley\r\nxcopy /E /I /Q /Y \"%s\\kit_min\" \"%%LAST%%\" >nul || exit /b 1\r\n")
                                                   TEXT("echo %%LAST%%\\kit.json 1 bytes %s meshes=3 archive=%s\r\nexit /b 0\r\n:valley\r\n")
                                                   TEXT("for %%%%I in (\"%%LAST%%\\..\") do xcopy /E /I /Q /Y \"%s\\valley_min\" \"%%%%~fI\" >nul || exit /b 1\r\n")
                                                   TEXT("echo %%LAST%% 1 bytes 0 sections=1\r\n"),
                                               *From, *Digest, Build, *From);
        return FFileHelper::SaveStringToFile(Script, *Exe, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ? Exe : FString();
    };
    FString Asked;
    const auto Pack = [&](const FString& Exe) {
        return [&Asked, Exe](const FString& Args, const FString& File, FString& Digest, FString& Why) {
            Asked = Args;
            FString Text;
            double Seconds = 0;
            return SCPrepareDeep::RunWriter(Exe, Args, Text, Seconds, Why) && FUCPrepared::SimPackDigest(File, Digest, Why);
        };
    };
    FUCScenario Scenario;
    Scenario.Valley.Emplace();
    Scenario.Valley->Seed = 7;
    Scenario.Valley->Body = TEXT("Data/fixture/body.socpak");
    const FUCScenario::FValley& Key = *Scenario.Valley;
    const FString Archive = TEXT("X:/no archive.p4k");
    FFiles Written;
    const FString Good = Writer(TEXT("good.cmd"), KitDigest, TEXT("b1"));
    if (!TestTrue(TEXT("the kit and the valley are written: ") + Error, Write(Id, Key, Good, Archive, TEXT("b1"), Pack(Good), Written, Error))) return false;
    const FString Folder = Scratch(*Id);
    FString Calls, KeyText, PackDigest, WriterDigest;
    FFileHelper::LoadFileToString(Calls, *(Tools / TEXT("calls.txt")));
    TestTrue(TEXT("the kit's command: ") + Calls,
             Calls.Contains(FString::Printf(TEXT("--p4k \"%s\" kit --key \"%s/key.json\" \"%s/kit\""), *Archive, *Folder, *Folder)));
    TestEqual(TEXT("the valley's command"), Asked,
              FString::Printf(TEXT("valley --kit \"%s/kit/kit.json\" --key \"%s/key.json\" --id \"%s\" \"%s/env.ucpack\""), *Folder, *Folder, *Id, *Folder));
    TestTrue(TEXT("the key is the definition's"), FFileHelper::LoadFileToString(KeyText, *(Folder / TEXT("key.json"))) && KeyText == Key.KeyJson());
    FUCPrepared::SimPackDigest(Fixtures() / TEXT("valley_min/env.ucpack"), PackDigest, Error);
    SCPrepareDeep::FileDigest(Good, WriterDigest, Error);
    TestTrue(TEXT("what the level is stamped with"), Written.Stamp == FStamp{SCPrepareDeep::TextDigest(Key.KeyJson()), KitDigest, PackDigest, WriterDigest, LeafSettings()});
    FFiles Other;
    const FString Lying = Writer(TEXT("lying.cmd"), KitDigest.Reverse(), TEXT("b1"));
    TestFalse(TEXT("a kit that is not the printed one"), Write(Id, Key, Lying, Archive, TEXT("b1"), Pack(Lying), Other, Error));
    TestTrue(Error, Error.Contains(TEXT("printed")));
    TestFalse(TEXT("a kit from another archive"), Write(Id, Key, Good, Archive, TEXT("b2"), Pack(Good), Other, Error));
    TestTrue(Error, Error.Contains(TEXT("archive build")));

    // The files as read, with a core that rises 100 mm a metre in X and 40 in Y.
    FValley Valley;
    const auto Slope = [](int32 X, int32 Y) { return (X - 64) * 100 + (Y - 64) * 40; };
    if (!CopyFiles(Copy, Slope, Written) || !TestTrue(TEXT("the files read: ") + Error, Read(Written, Valley, Error))) return false;
    TestTrue(TEXT("their sizes"), Valley.Meshes.Num() == 3 && Valley.Surfaces.Num() == 3 && Valley.Tiles.Num() == 16 && Valley.Contact.Num() == 16 && Valley.Instances.Num() == 9);
    TestTrue(TEXT("the plants and the rock"), Valley.Meshes[0].bPlant && !Valley.Meshes[1].bPlant && Valley.Meshes[2].bPlant);
    // A tile of the core at the ring: its own posts, then the ring's (flat, 0) between its posts, on the ring's triangles.
    const FTile* Corner = Valley.Tiles.FindByPredicate([](const FTile& T) { return T.Name() == TEXT("core_1_0"); });
    const FSCTerrainTile Tile = GroundTile(Valley, *Corner);
    const auto At = [](const FSCTerrainTile& T, int32 X, int32 Y) { return T.Heights[(Y + 1) * T.Stride() + X + 1]; };
    TestTrue(TEXT("a core tile's size and place"), Tile.Quads == 64 && Tile.StepMm == 1000 && Tile.Heights.Num() == 67 * 67 && Tile.Weights.Num() == 67 * 67 &&
                                                       Tile.CentreMm.X == 32000 && Tile.CentreMm.Y == -32000 && Tile.CentreMm.Z % 1280 == 0);
    TestTrue(TEXT("its height lies in the middle"), FMath::Abs(Tile.CentreMm.Z - (Slope(64, 0) + Slope(128, 64)) / 2) <= 640);
    TestTrue(TEXT("its posts"), At(Tile, 0, 0) == Slope(64, 0) && At(Tile, 64, 64) == Slope(128, 64) && At(Tile, 10, 20) == Slope(74, 20));
    TestTrue(TEXT("its neighbour's post"), At(Tile, -1, 5) == Slope(63, 5) && At(Tile, 7, 65) == Slope(71, 65));
    TestTrue(TEXT("the ring's beyond the core"), At(Tile, 65, 10) == 0 && At(Tile, 10, -1) == 0);
    // The ring: posts on a plane that is no multiple of the core's, so between its posts and beyond its border it is that plane.
    for (int32 Y = 0; Y < 33; ++Y)
        for (int32 X = 0; X < 33; ++X) Valley.Ring.Heights[Y * 33 + X] = (X - 16) * 800 - (Y - 16) * 240;
    const FSCTerrainTile Beside = GroundTile(Valley, *Corner), Outer = GroundTile(Valley, Valley.Tiles[4]);
    TestTrue(TEXT("the ring's slope between its posts"), At(Beside, 65, 11) == (64 + 1) * 100 - (11 - 64) * 30 && At(Beside, 3, -1) == 3 * 100 + 65 * 30);
    TestTrue(TEXT("the ground goes on beyond the ring"), Outer.CentreMm.X == -96000 && At(Outer, 0, 0) == -16 * 800 + 16 * 240 && At(Outer, -1, -1) == -17 * 800 + 17 * 240);
    Valley.Far.Posts = 33;
    Valley.Far.StepMm = 32000;
    Valley.Far.TileQuads = 4;
    Valley.Far.Heights.Init(17000, 33 * 33);
    const FSCTerrainTile Horizon = GroundTile(Valley, Valley.Tiles[4]);
    TestTrue(TEXT("ring normals sample the far ground beyond its edge"), At(Horizon, -1, -1) == 17000 && At(Horizon, 0, 0) == At(Outer, 0, 0));

    // Refused: a file that is not the one that valley.json names, and one that names it but does not fit.
    const FString Instances = Copy / TEXT("instances.bin"), Json = Copy / TEXT("valley.json");
    TArray<uint8> Bytes;
    FString Text, Before, After;
    FFileHelper::LoadFileToArray(Bytes, *Instances);
    FFileHelper::LoadFileToString(Text, *Json);
    // An upright stump can use the same scatter path, but its source biome tag is zero.
    const FString KitJson = Written.KitFolder / TEXT("kit.json");
    FString KitText, Tagged, Untagged;
    FValley WithStump;
    if (!FFileHelper::LoadFileToString(KitText, *KitJson) || !SCPrepareDeep::FileDigest(KitJson, Tagged, Error) ||
        !FFileHelper::SaveStringToFile(KitText.Replace(TEXT("\"mesh\": 2,"), TEXT("\"mesh\": 2, \"biome_tag\": 0,")), *KitJson,
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
        !SCPrepareDeep::FileDigest(KitJson, Untagged, Error) ||
        !FFileHelper::SaveStringToFile(Text.Replace(*Tagged, *Untagged), *Json, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
        !TestTrue(TEXT("the kit with an untagged plant reads"), Read(Written, WithStump, Error))) return false;
    TestTrue(TEXT("the untagged plant scatters with contact and has no wind rig"),
        WithStump.Meshes[2].bPlant && !WithStump.Meshes[2].bLiving && WithStump.Instances.Num() == 9 && WithStump.Contact.Num() == 16);
    Text = Text.Replace(*Tagged, *Untagged);
    SCPrepareDeep::FileDigest(Instances, Before, Error);
    Bytes.SetNum(Bytes.Num() - 32);
    FFileHelper::SaveArrayToFile(Bytes, *Instances);
    TestFalse(TEXT("another instances.bin"), Read(Written, Valley, Error));
    TestTrue(Error, Error.Contains(TEXT("instances.bin has the digest")));
    SCPrepareDeep::FileDigest(Instances, After, Error);
    FFileHelper::SaveStringToFile(Text.Replace(*Before, *After), *Json, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    TestFalse(TEXT("too few instances for the tiles"), Read(Written, Valley, Error));
    TestTrue(Error, Error.Contains(TEXT("does not fit")));

    // The stamp, and the deep check: the definition's key, the record's pack and the writer.
    FUCPrepared Record;
    Record.Scenario = Id;
    Record.ProvenanceWriter = WriterDigest;
    Record.Environments.AddDefaulted();
    Record.Environments[0].Level = Level;
    Record.Environments[0].PackDigest = PackDigest;
    const FStamp Stamp{SCPrepareDeep::TextDigest(Key.KeyJson()), KitDigest, PackDigest, WriterDigest, LeafSettings()};
    TestTrue(TEXT("no stamp"), Problem(Record, Scenario, Good).Contains(TEXT("has no valley stamp")));
    Files.MakeDirectory(*FPaths::GetPath(StampFile), true);
    FFileHelper::SaveStringToFile(FString::Printf(TEXT("%d\nb1\nsave\n"), FUCPrepared::StampFormat) + StampLines(Stamp) + TEXT("\n"), *StampFile);
    FStamp Saved;
    TestTrue(TEXT("the stamp reads back"), ReadStamp(Level, Saved) && Saved == Stamp);
    {
        const auto& Vars = IConsoleManager::Get();
        auto* Cut = Vars.FindConsoleVariable(TEXT("sc.Import.CutLeaves"));
        auto* Texels = Vars.FindConsoleVariable(TEXT("sc.Import.LeafErrorTexels"));
        if (!TestNotNull(TEXT("leaf switch"), Cut) || !TestNotNull(TEXT("leaf error"), Texels)) return false;
        const FName Tag(TEXT("UnrealCitizen.Prepare.ValleyFiles"));
        const IConsoleVariable::FSetContext Override(EConsoleVariableFlags(ECVF_SetByConsole | ECVF_Set_ReplaceExistingTag), Tag);
        ON_SCOPE_EXIT { Cut->Unset(ECVF_SetByConsole, Tag); Texels->Unset(ECVF_SetByConsole, Tag); };
        Cut->Set(1, Override);
        Texels->Set(6.f, Override);
        FStamp CutStamp = Saved;
        CutStamp.Leaves = LeafSettings();
        const int32 Version = FSCMeshImporter::LeafOutlineVersion();
        TestEqual(TEXT("the default stamp uses the importer cutter version"), CutStamp.Leaves, LeafSettings({Version}));
        FStamp Changed = CutStamp;
        Changed.Leaves = LeafSettings({Version + 1});
        TestTrue(TEXT("another cutter version invalidates the stamp"), Changed != CutStamp);
        Texels->Set(12.f, Override);
        Changed.Leaves = LeafSettings();
        TestTrue(TEXT("another error invalidates the stamp"), Changed != CutStamp);
        Texels->Set(6.f, Override);
        Cut->Set(0, Override);
        Changed.Leaves = LeafSettings();
        TestTrue(TEXT("turning off leaf cutting invalidates the stamp"), Changed != CutStamp);
    }
    TestEqual(TEXT("the level is the definition's"), Problem(Record, Scenario, Good), FString());
    TestTrue(TEXT("a rebuilt writer"), Problem(Record, Scenario, Lying).Contains(TEXT("generator changed")));
    Scenario.Valley->Seed = 8;
    TestTrue(TEXT("another key"), Problem(Record, Scenario, Good).Contains(TEXT("another key")));
    Scenario.Valley->Seed = 7;
    Record.Environments[0].PackDigest = KitDigest;
    TestTrue(TEXT("another pack"), Problem(Record, Scenario, Good).Contains(TEXT("another valley")));
    Scenario.Valley.Reset();
    TestEqual(TEXT("a scenario without a valley"), Problem(Record, Scenario, Good), FString());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPrepareValleyLevelTest, "UnrealCitizen.Prepare.ValleyLevel", ValleyFlags)
bool FSCPrepareValleyLevelTest::RunTest(const FString&)
{
    const FString Base = TEXT("/Game/SC/Tests/W6Valley/"), Level = Base + TEXT("Maps/W6ValleyFixture"), Root = Base + TEXT("Level"), Shared = Base + TEXT("Shared");
    const FString Folder = Scratch(TEXT("w6_level")), ContentFolder = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Base));
    ULevelEditorSubsystem* Levels = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>();
    // Nothing of the fixture stays loaded: what is checked below comes from its files.
    const auto Unload = [&Base] {
        GEditor->NewMap(false);
        for (TObjectIterator<UPackage> It; It; ++It)
            if (It->GetName().StartsWith(Base))
                ForEachObjectWithPackage(*It, [](UObject* Object) {
                    Object->ClearFlags(RF_Standalone);
                    return true;
                });
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
        int32 Left = 0;
        for (TObjectIterator<UPackage> It; It; ++It) Left += It->GetName().StartsWith(Base);
        return Left;
    };
    const auto Clean = [&] {
        Unload();
        TArray<FString> Removed;
        IFileManager::Get().FindFilesRecursive(Removed, *ContentFolder, TEXT("*.u*"), true, false);
        IFileManager::Get().DeleteDirectory(*ContentFolder, false, true);
        IFileManager::Get().DeleteDirectory(*Folder, false, true);
        IAssetRegistry::GetChecked().ScanModifiedAssetFiles(Removed);
    };
    Clean();
    const bool bKeepFixture = FParse::Param(FCommandLine::Get(), TEXT("UCValleyKeepFixture"));
    ON_SCOPE_EXIT { if (!bKeepFixture || HasAnyErrors()) Clean(); };

    SCPrepareValley::FFiles Files;
    FString Error;
    if (bKeepFixture)
    {
        Files.Folder = Fixtures() / TEXT("valley_min");
        Files.KitFolder = Fixtures() / TEXT("kit_min");
    }
    // The prep checks use one 2.5 m post to distinguish the surface from a flat grid.
    else
    {
        if (!TestTrue(TEXT("the fixtures"), CopyFiles(Folder, [](int32 X, int32 Y) { return X == 96 && Y == 100 ? 2500 : 0; }, Files))) return false;
        const FString Kit = Files.KitFolder / TEXT("kit.json"), Valley = Files.Folder / TEXT("valley.json");
        FString KitJson, ValleyJson, Before, After;
        if (!TestTrue(TEXT("the fixture kit has untagged cover"),
            FFileHelper::LoadFileToString(KitJson, *Kit) &&
            SCPrepareDeep::FileDigest(Kit, Before, Error) &&
            KitJson.ReplaceInline(TEXT("\"mesh\": 0,"), TEXT("\"mesh\": 0, \"biome_tag\": 0,")) == 1 &&
            FFileHelper::SaveStringToFile(KitJson, *Kit, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
            SCPrepareDeep::FileDigest(Kit, After, Error) &&
            FFileHelper::LoadFileToString(ValleyJson, *Valley) &&
            ValleyJson.ReplaceInline(*Before, *After) == 1 &&
            FFileHelper::SaveStringToFile(ValleyJson, *Valley, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))) return false;
    }
    if (!TestTrue(TEXT("a new level"), Levels->NewLevel(Level, false)) ||
        !TestTrue(TEXT("the level is filled: ") + Error,
                  SCPrepareValley::Fill(*GEditor->GetEditorWorldContext().World(), Files, TEXT("w6.valley"), Root, Shared, TEXT("b1"), -5.0, Error)))
    {
        AddError(Error);
        return false;
    }
    if (bKeepFixture) return true;
    // Saving a resident plant a second time must retain the source checked after reload.
    for (TActorIterator<ASCVehicle> It(GEditor->GetEditorWorldContext().World()); It; ++It)
    {
        TInlineComponentArray<UInstancedSkinnedMeshComponent*> Skinned(*It);
        for (auto* C : Skinned)
        {
            auto* Mesh = Cast<USkeletalMesh>(C->GetSkinnedAsset());
            if (!TestTrue(TEXT("resident plant has source geometry"), Mesh && Mesh->HasMeshDescription(0))) return false;
            UPackage* Package = Mesh->GetPackage();
            const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
            Package->MarkPackageDirty();
            FSavePackageArgs Save;
            Save.TopLevelFlags = RF_Public | RF_Standalone;
            if (!TestTrue(TEXT("the resident plant saves again"), UPackage::SavePackage(Package, Mesh, *File, Save))) return false;
        }
    }
    TestEqual(TEXT("packages still loaded"), Unload(), 0);
    FVector Translation;
    FString Bay;
    if (!TestTrue(TEXT("the level loads, with its one actor: ") + Error, SCPrepareDeep::ReadPresentation(Level, Translation, Bay, Error))) return false;
    TestTrue(TEXT("it stands on the floor, without a ship bay"), Translation.Equals(FVector(0, 0, -5), 0.001) && Bay.IsEmpty());
    UWorld* World = GEditor->GetEditorWorldContext().World();
    const ASCVehicle* Actor = nullptr;
    for (TActorIterator<ASCVehicle> It(World); It; ++It) Actor = *It;
    if (!TestNotNull(TEXT("the actor"), Actor)) return false;
    FAssetCompilingManager::Get().FinishAllCompilation(); // an editor loads meshes in the background, and a body follows its mesh

    // Every component has a saved mesh, and a saved material in every slot.
    int32 Ground = 0, Contact = 0, Instances = 0, Plants = 0, Covers = 0;
    TArray<UStaticMeshComponent*> Components;
    Actor->GetComponents(Components);
    const auto IsSaved = [&Base](const UObject* Object) { return Object && Object->GetPackage()->GetName().StartsWith(Base); };
    for (const UStaticMeshComponent* C : Components)
    {
        const UStaticMesh* Mesh = C->GetStaticMesh();
        if (!TestTrue(C->GetName() + TEXT(" has a saved mesh"), IsSaved(Mesh))) continue;
        for (int32 Slot = 0; Slot < Mesh->GetStaticMaterials().Num(); ++Slot)
            TestTrue(FString::Printf(TEXT("%s has a saved material in slot %d"), *C->GetName(), Slot),
                     C->OverrideMaterials.IsValidIndex(Slot) && IsSaved(C->OverrideMaterials[Slot]) && C->OverrideMaterials[Slot]->IsA<UMaterialInstanceConstant>());
        TestTrue(C->GetName() + TEXT(" is movable"), C->Mobility == EComponentMobility::Movable);
        const bool bHidden = C->ComponentHasTag(TEXT("SCGameCollision"));
        TestEqual(C->GetName() + TEXT("'s collision"), C->GetCollisionProfileName(), FName(bHidden ? TEXT("BlockAll") : TEXT("NoCollision")));
        TestEqual(C->GetName() + TEXT(" is seen"), C->IsVisible() && !C->bHiddenInGame, !bHidden);
        if (const auto* I = Cast<UInstancedStaticMeshComponent>(C))
        {
            Instances += I->GetInstanceCount();
            Plants += I->GetWorldPositionOffsetDisableDistance() > 0 ? I->GetInstanceCount() : 0;
            Covers += I->ComponentHasTag(TEXT("SCCover")) ? I->GetInstanceCount() : 0;
            if (I->ComponentHasTag(TEXT("SCCover")))
                TestTrue(I->GetName() + TEXT(" has no wind on untagged cover"),
                    I->GetWorldPositionOffsetDisableDistance() == 0 && !I->bEvaluateWorldPositionOffset);
            TestTrue(I->GetName() + TEXT(" has its floats"), I->NumCustomDataFloats == 4 && I->PerInstanceSMCustomData.Num() == 4 * I->GetInstanceCount() &&
                                                                 FMath::IsNearlyEqual(I->PerInstanceSMCustomData[0], 1.f) && FMath::IsNearlyEqual(I->PerInstanceSMCustomData[1], 128 / 255.f));
        }
        else if (bHidden)
        {
            ++Contact;
            const FBodyInstance* Body = C->GetBodyInstance();
            TestTrue(C->GetName() + TEXT(" has a body"), Body && Body->IsValidBodyInstance());
        }
        else
        {
            ++Ground;
            TestTrue(C->GetName() + TEXT(" is ground for Lumen"), C->bLumenHeightfield && Mesh->IsNaniteEnabled());
            for (const TCHAR* Name : {TEXT("GroundColorArray"), TEXT("GroundNormalArray"), TEXT("GroundSmoothHeightArray"), TEXT("GroundLayerAtlas")})
            {
                UTexture* Picture = nullptr;
                C->GetMaterial(0)->GetTextureParameterValue(FMaterialParameterInfo(Name), Picture);
                TestTrue(FString::Printf(TEXT("%s has its picture %s"), *C->GetName(), Name), IsSaved(Picture));
            }
            FLinearColor TilePack;
            TestTrue(C->GetName() + TEXT(" has the first layer's tile"),
                     C->GetMaterial(0)->GetVectorParameterValue(FMaterialParameterInfo(TEXT("LayerTile0")), TilePack) && TilePack.R == 2.f);
            const TArray<float>& Cpd = C->GetCustomPrimitiveData().Data;
            TestTrue(C->GetName() + TEXT(" has a valid 1-based GroundAtlasSlot in CPD 3"), Cpd.Num() >= 6 && Cpd[3] >= 1.f && Cpd[4] > 0.f && Cpd[5] >= 1.f);
        }
    }
    // Trees and any early-voxel cover keep their prepared provider after reloading the level.
    const FVector Tree(800, -500, -5);
    int32 There = 0, Woody = 0, WoodyComponents = 0;
    TArray<UInstancedSkinnedMeshComponent*> Skinned;
    Actor->GetComponents(Skinned);
    for (const auto* C : Skinned)
    {
        int32 StartCull, EndCull;
        C->GetCullDistances(StartCull, EndCull);
        TestEqual(C->GetName() + TEXT(" has no distance cutoff"), EndCull, 0);
        const bool bCover = C->ComponentHasTag(SCPlantWind::CoverTag);
        const int32 Count = C->GetInstanceCount();
        WoodyComponents += !bCover;
        Woody += bCover ? 0 : Count;
        Covers += bCover ? Count : 0;
        Plants += Count;
        Instances += Count;
        TestTrue(C->GetName() + TEXT(" has saved mesh and wind provider"),
            IsSaved(C->GetSkinnedAsset()) && IsSaved(C->GetTransformProvider()));
        const auto* Mesh = Cast<USkeletalMesh>(C->GetSkinnedAsset());
        const FMeshDescription* Description = Mesh ? Mesh->GetMeshDescription(0) : nullptr;
        TestTrue(C->GetName() + TEXT(" has persisted source geometry"), Description && Description->Triangles().Num() > 0);
        TestEqual(C->GetName() + TEXT(" does not block"), C->GetCollisionProfileName(), FName(TEXT("NoCollision")));
        for (int32 Slot = 0; Slot < C->GetNumMaterials(); ++Slot)
            TestTrue(FString::Printf(TEXT("%s has a saved material override in slot %d"), *C->GetName(), Slot),
                C->OverrideMaterials.IsValidIndex(Slot) && IsSaved(C->OverrideMaterials[Slot]) &&
                C->OverrideMaterials[Slot]->IsA<UMaterialInstanceConstant>());
        for (int32 K = 0; K < Count; ++K)
        {
            const auto Id = C->GetInstanceId(K);
            FTransform At;
            float Custom[4]{};
            int32 Track = INDEX_NONE;
            TestTrue(C->GetName() + TEXT(" keeps instance data and track"), C->GetCustomData(Id, MakeArrayView(Custom)) &&
                FMath::IsNearlyEqual(Custom[0], 1.f) && FMath::IsNearlyEqual(Custom[1], 128 / 255.f) &&
                C->GetInstanceAnimationIndex(Id, Track) && Track >= 0);
            if (!bCover && C->GetInstanceTransform(Id, At, true))
                There += At.GetLocation().Equals(Tree, .1) && At.GetScale3D().Equals(FVector::OneVector, .001) &&
                    At.GetRotation().Equals(FQuat::Identity, .001);
        }
    }
    TestEqual(TEXT("every fixture tree is skinned"), Woody, 3);
    TestEqual(TEXT("one component shares the tree's poses across tiles"), WoodyComponents, 1);
    FUCValleyData Load;
    TMap<FIntVector, int32> TreesByTile;
    if (!Load.Read(*World, Files.Folder, Error, &TreesByTile))
    {
        AddError(TEXT("the load test reads the prepared fixture: ") + Error);
        return false;
    }
    TestEqual(TEXT("the load test reads three tiles with trees"), TreesByTile.Num(), 3);
    TestEqual(TEXT("the core's east tile has one tree"), TreesByTile.FindRef(FIntVector(1, 0, 0)), 1);
    TestEqual(TEXT("the core's west tile has one tree"), TreesByTile.FindRef(FIntVector(0, 1, 0)), 1);
    TestEqual(TEXT("the ring tile has one tree"), TreesByTile.FindRef(FIntVector(3, 1, 1)), 1);
    const auto* TreePart = Load.Parts.Find(FIntVector(2, 0, 0));
    if (TestNotNull(TEXT("the load test's tree part"), TreePart))
    {
        if (TestEqual(TEXT("each load copy gets both core trees"), TreePart->Full.Transforms.Num(), 2))
        {
            TestTrue(TEXT("the east tree is read from the east tile"), TreePart->Full.Transforms[0].GetLocation().Equals(FVector(800, -500, 0), .1));
            TestTrue(TEXT("the west tree is read from the west tile"), TreePart->Full.Transforms[1].GetLocation().Equals(FVector(-1400, 1200, 0), .1));
        }
        TestEqual(TEXT("the sparse load copy keeps both blocking trees"), TreePart->BlockersAndRocks.Transforms.Num(), 2);
    }
    TestTrue(FString::Printf(TEXT("ground %d, contact %d, instances %d, plants %d, covers %d"), Ground, Contact, Instances, Plants, Covers),
             Ground == 16 && Contact == 16 && Instances == 9 && Plants == 3 && Covers == 3);
    // The raised post is in the core's last tile, where it was put; the others are flat.
    for (const UStaticMeshComponent* C : Components)
        if (C->GetName().StartsWith(TEXT("Ground_")))
            TestTrue(C->GetName() + TEXT("'s highest post"),
                     FMath::IsNearlyEqual(C->Bounds.GetBox().Max.Z, C->GetName() == TEXT("Ground_core_1_1") ? 245.0 : -5.0, 0.2));
    TestEqual(TEXT("the tree stands where the valley has it"), There, 1);

    World->Tick(LEVELTICK_All, 1.f / 60.f); // the loaded bodies reach the scene's queries
    // What a trace, the camera and a body meet: the ground, the trunk; not the grass.
    for (const ECollisionChannel Channel : {ECC_Visibility, ECC_Camera, ECC_Pawn})
    {
        const FString Name = StaticEnum<ECollisionChannel>()->GetNameStringByValue(Channel);
        // A pawn as wide as a body; the others as the game asks them.
        const FCollisionShape Body = FCollisionShape::MakeCapsule(30, 88);
        const auto Meets = [&](const FVector& From, const FVector& To, FHitResult& Hit) {
            return Channel == ECC_Pawn ? World->SweepSingleByChannel(Hit, From, To, FQuat::Identity, Channel, Body) : World->LineTraceSingleByChannel(Hit, From, To, Channel);
        };
        FHitResult Hit;
        TestTrue(Name + TEXT(" meets the ground"), Meets(FVector(1200, 500, 300), FVector(1200, 500, -300), Hit) && FMath::Abs(Hit.ImpactPoint.Z + 5) < 0.2);
        TestTrue(Name + TEXT(" meets the trunk"), Meets(FVector(600, -500, 100), FVector(1000, -500, 100), Hit) && Hit.ImpactPoint.X > 750 && Hit.ImpactPoint.X < 800);
        TestFalse(Name + TEXT(" passes the grass"), Meets(FVector(600, 500, 100), FVector(1000, 500, 100), Hit));
        if (Channel == ECC_Pawn) continue;
        TestFalse(Name + TEXT(" passes the grass at its foot"), Meets(FVector(600, 500, 5), FVector(1000, 500, 5), Hit));
    }
    FCollisionQueryParams Material;
    Material.bReturnPhysicalMaterial = true;
    FHitResult Hit;
    World->LineTraceSingleByChannel(Hit, FVector(1200, 500, 300), FVector(1200, 500, -300), ECC_Visibility, Material);
    TestEqual(TEXT("the ground's surface"), USCFootSurface::FromHit(Hit, NAME_None), FName(TEXT("earth")));
    World->LineTraceSingleByChannel(Hit, FVector(600, -500, 100), FVector(1000, -500, 100), ECC_Visibility, Material);
    TestEqual(TEXT("the trunk's surface"), USCFootSurface::FromHit(Hit, NAME_None), FName(TEXT("wood")));

    // The sky of the daylight map.
    int32 Suns = 0, Skies = 0, Airs = 0;
    for (TActorIterator<ADirectionalLight> It(World); It; ++It) Suns += It->GetLightComponent()->Mobility == EComponentMobility::Movable;
    for (TActorIterator<ASkyLight> It(World); It; ++It) Skies += It->GetLightComponent()->bRealTimeCapture;
    for (TActorIterator<ASkyAtmosphere> It(World); It; ++It) ++Airs;
    TestTrue(TEXT("one sun, one sky light, one atmosphere"), Suns == 1 && Skies == 1 && Airs == 1);
    return true;
}
#endif
