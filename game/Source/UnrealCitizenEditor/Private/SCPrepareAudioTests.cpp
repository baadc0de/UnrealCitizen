// WP-O1-4: a package's audio staged beside its prepared level, and its media made SoundWave assets (SCPrepareAudio.h).
#include "Misc/AutomationTest.h"
#include "SCPackageSource.h"
#include "SCPrepareAudio.h"
#include "Sound/SoundWave.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPrepareAudioTest, "SCBridge.Prepare.AudioStaging",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPrepareAudioTest::RunTest(const FString&)
{
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("SCPrepareAudio") / FGuid::NewGuid().ToString());
    const FString Export = Root / TEXT("export"), Target = Root / TEXT("Content/SCAudio/Level");
    auto Put = [&](const FString& Rel, const FString& Text) { FFileHelper::SaveStringToFile(Text, *(Export / Rel)); };
    const FString Scene = TEXT("Packages/P/scene.json");
    Put(Scene, TEXT("{\"interiors\": [{\"name\": \"room\", \"audio_spots\": [{\"id\": 1}], \"room_volumes\": [], \"placements\": [1, 2]}, {\"name\": \"bare\"}]}"));
    Put(TEXT("Packages/P/audio.json"), TEXT("{\"media\": {\"1\": {\"file\": \"Packages/P/Audio/1.ogg\"}, \"2\": {\"file\": \"\"}}, ")
                                       TEXT("\"environments\": {\"e\": {\"impulse_response\": {\"file\": \"Packages/P/Audio/ir/e.f32\"}}, \"dry\": {}}}"));
    Put(TEXT("Packages/P/Audio/1.ogg"), TEXT("ogg"));
    Put(TEXT("Packages/P/Audio/ir/e.f32"), TEXT("ir"));
    FSCFolderPackageSource Source(Export);

    int32 Files = 0;
    FString Error;
    TestTrue(TEXT("staged: ") + Error, SCPrepareAudio::Stage(Source, Scene, Target, Files, Error));
    TestEqual(TEXT("the impulse response only (the media are SoundWave assets)"), Files, 1);
    FString Text;
    TestTrue(TEXT("audio.json beside the package path"), FFileHelper::LoadFileToString(Text, *(Target / TEXT("Packages/P/audio.json"))) && Text.Contains(TEXT("1.ogg")));
    TestFalse(TEXT("no media staged"), FPaths::FileExists(Target / TEXT("Packages/P/Audio/1.ogg")));
    TestTrue(TEXT("the impulse response"), FPaths::FileExists(Target / TEXT("Packages/P/Audio/ir/e.f32")));
    TestTrue(TEXT("the interiors' records"), FFileHelper::LoadFileToString(Text, *(Target / TEXT("Packages/P/audio_interiors.json"))));
    TestTrue(TEXT("... per interior its audio records"), Text.Contains(TEXT("\"name\":\"room\"")) && Text.Contains(TEXT("\"audio_spots\":[{\"id\":1}]")));
    TestTrue(TEXT("... an interior without them has empty lists"), Text.Contains(TEXT("\"name\":\"bare\",\"audio_spots\":[],\"audio_areas\":[],\"room_volumes\":[]")));
    TestFalse(TEXT("... nothing else of the scene"), Text.Contains(TEXT("placements")));
    TestFalse(TEXT("no staging folder is left"), IFileManager::Get().DirectoryExists(*(Target + TEXT(".staging"))));

    // A payload the manifest lists is missing: refused, and the previous staging stays.
    IFileManager::Get().Delete(*(Export / TEXT("Packages/P/Audio/ir/e.f32")));
    TestFalse(TEXT("a missing payload is refused"), SCPrepareAudio::Stage(Source, Scene, Target, Files, Error));
    TestTrue(TEXT("... named"), Error.Contains(TEXT("e.f32")));
    TestTrue(TEXT("... the previous staging stays"), FPaths::FileExists(Target / TEXT("Packages/P/Audio/ir/e.f32")));
    // No audio.json (an export before cache format 36).
    IFileManager::Get().Delete(*(Export / TEXT("Packages/P/audio.json")));
    TestFalse(TEXT("no audio.json is refused"), SCPrepareAudio::Stage(Source, Scene, Target, Files, Error));
    IFileManager::Get().DeleteDirectory(*Root, false, true);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPrepareWavesTest, "SCBridge.Prepare.AudioWaves", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPrepareWavesTest::RunTest(const FString&)
{
    // A media audio.json lists must exist and decode; the failure names it and nothing is saved.
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("SCPrepareWaves") / FGuid::NewGuid().ToString());
    auto Put = [&](const FString& Rel, const FString& Text) { FFileHelper::SaveStringToFile(Text, *(Root / Rel)); };
    const FString Scene = TEXT("Packages/P/scene.json");
    Put(Scene, TEXT("{}"));
    Put(TEXT("Packages/P/audio.json"), TEXT("{\"media\": {\"7\": {\"file\": \"Packages/P/Audio/7.ogg\"}, \"8\": {\"file\": \"\"}}}"));
    FSCFolderPackageSource Source(Root);
    const FString Folder = TEXT("/Game/SCTests/PrepareWaves_") + FGuid::NewGuid().ToString();
    TMap<uint32, TObjectPtr<USoundWave>> Waves;
    FString Error;
    TestFalse(TEXT("a missing media is refused"), SCPrepareAudio::MakeWaves(Source, Scene, Folder, Waves, Error));
    TestTrue(TEXT("... named: ") + Error, Error.Contains(TEXT("7.ogg")));
    Put(TEXT("Packages/P/Audio/7.ogg"), TEXT("not an ogg"));
    Error.Reset();
    TestFalse(TEXT("a media that does not decode is refused"), SCPrepareAudio::MakeWaves(Source, Scene, Folder, Waves, Error));
    TestTrue(TEXT("... named: ") + Error, Error.Contains(TEXT("7.ogg")));
    TestEqual(TEXT("nothing made"), Waves.Num(), 0);
    // A manifest without media makes none.
    Put(TEXT("Packages/P/audio.json"), TEXT("{\"media\": {}}"));
    TestTrue(TEXT("no media: nothing to make"), SCPrepareAudio::MakeWaves(Source, Scene, Folder, Waves, Error) && Waves.IsEmpty());
    IFileManager::Get().DeleteDirectory(*Root, false, true);
    return true;
}

// VIEW-4: which staged records make a level without sound (the prep step then keeps no audio for it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPrepareAudioSilentTest, "SCBridge.Prepare.AudioSilent",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPrepareAudioSilentTest::RunTest(const FString&)
{
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("SCPrepareAudio") / FGuid::NewGuid().ToString());
    const FString Export = Root / TEXT("export"), Target = Root / TEXT("Content/SCAudio/Level");
    auto Put = [&](const FString& Rel, const FString& Text) { FFileHelper::SaveStringToFile(Text, *(Export / Rel)); };
    const FString Scene = TEXT("Packages/P/scene.json");
    const FSCFolderPackageSource Source(Export);
    auto Staged = [&](const TCHAR* What, const FString& Manifest, const FString& SceneJson) {
        Put(TEXT("Packages/P/audio.json"), Manifest);
        Put(Scene, SceneJson);
        int32 Files = 0;
        FString Error;
        TestTrue(FString(What) + TEXT(" stages: ") + Error, SCPrepareAudio::Stage(Source, Scene, Target, Files, Error));
        return SCPrepareAudio::IsSilent(Target, Scene);
    };
    const FString Empty = TEXT("{\"version\": 1, \"triggers\": {}, \"nodes\": [], \"buses\": {}, \"media\": {}, \"environments\": {}, \"rooms\": {}, \"entity_classes\": {}}");
    TestTrue(TEXT("a cargo box: nothing to play, mix or place"), Staged(TEXT("a box"), Empty, TEXT("{\"interiors\": []}")));
    TestTrue(TEXT("an interior without records is silent too"),
             Staged(TEXT("an empty interior"), Empty, TEXT("{\"interiors\": [{\"name\": \"a\", \"audio_spots\": [], \"audio_areas\": [], \"room_volumes\": []}]}")));
    TestFalse(TEXT("a trigger makes sound"),
              Staged(TEXT("a trigger"), TEXT("{\"version\": 1, \"triggers\": {\"Play_Synthetic\": {\"status\": \"playable\"}}, \"nodes\": [], \"buses\": {}, \"media\": {}}"),
                     TEXT("{\"interiors\": []}")));
    TestFalse(TEXT("a placed spot makes sound"),
              Staged(TEXT("a spot"), Empty,
                     TEXT("{\"interiors\": [{\"name\": \"a\", \"audio_spots\": [{\"entity_id\": \"s\", \"play_trigger\": \"Play_Synthetic\", \"position\": [0, 0, 0]}]}]}")));
    TestFalse(TEXT("a room volume is kept (the level's rooms are registered from these records)"),
              Staged(TEXT("a room"), Empty, TEXT("{\"interiors\": [{\"name\": \"a\", \"room_volumes\": [{\"kind\": \"sphere\"}]}]}")));
    IFileManager::Get().DeleteDirectory(*Target, false, true);
    TestFalse(TEXT("records that do not read are not called silent"), SCPrepareAudio::IsSilent(Target, Scene));
    IFileManager::Get().DeleteDirectory(*Root, false, true);
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
