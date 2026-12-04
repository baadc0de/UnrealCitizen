// Automation tests of the music player's archive changes (SCBridge.Music.*, GAME-5): a prepared cue is kept through an
// archive opened, reopened or lost; a cue read from the archive stops. The cue ids, titles and the wave path are
// synthetic (the engine's 1 kHz ping stands in for a prepared wave: requested, never played). The voice itself needs an audio
// device and a viewer in the world, which a test world has not: the rule that decides for a playing voice is tested as
// the function the reset uses, and the reset on the request it keeps or drops.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Engine/World.h"
#include "SCMusicSubsystem.h"
#include "Sound/SoundWave.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMusicArchiveChangeTest, "SCBridge.Music.ArchiveChange", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMusicArchiveChangeTest::RunTest(const FString&)
{
    // The rule: requested, served by a prepared wave, and its voice (if it has one) plays that wave.
    TestTrue(TEXT("a prepared cue playing from its wave is kept"), USCMusicSubsystem::KeepsThroughArchiveChange(true, true, true, true));
    TestTrue(TEXT("a prepared cue whose wave is still loading is kept"), USCMusicSubsystem::KeepsThroughArchiveChange(true, true, false, false));
    TestFalse(TEXT("a cue read from the archive stops"), USCMusicSubsystem::KeepsThroughArchiveChange(true, false, true, false));
    TestFalse(TEXT("... also while its read is in flight"), USCMusicSubsystem::KeepsThroughArchiveChange(true, false, false, false));
    TestFalse(TEXT("a cue with a wave still playing from an archive read stops (the wave plays on the next request)"),
              USCMusicSubsystem::KeepsThroughArchiveChange(true, true, true, false));
    TestFalse(TEXT("nothing requested: nothing kept"), USCMusicSubsystem::KeepsThroughArchiveChange(false, false, false, false));

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    USCMusicSubsystem* Music = World->GetSubsystem<USCMusicSubsystem>();
    if (!TestNotNull(TEXT("the music subsystem of a game world"), Music)) return false;
    const FString Catalogue = TEXT("[{\"id\":\"prepared_cue\",\"title\":\"Prepared\",\"authored_name\":\"prepared\",\"seconds\":10},")
                              TEXT("{\"id\":\"archive_cue\",\"title\":\"Archive\",\"authored_name\":\"archive\",\"seconds\":20}]");
    // The archive's library lists both; the scenario prepared one of them.
    FSCTextResult Library;
    Library.bOK = true;
    Library.Json = Catalogue;
    Music->SetCatalogue(Library);
    Music->SetPrepared(Catalogue, {{TEXT("prepared_cue"), TEXT("/Engine/EngineSounds/1kSineTonePing")}});
    TestEqual(TEXT("both cues listed"), Music->GetCues().Num(), 2);

    // A prepared cue requested: an archive change keeps the request and its row.
    TestTrue(TEXT("the prepared cue is taken"), Music->Play(TEXT("prepared_cue")));
    int32 Revision = Music->GetCuesRevision();
    Music->ResetArchive();
    TestEqual(TEXT("the prepared cue is still the current one"), Music->GetCurrentId(), FString(TEXT("prepared_cue")));
    TestFalse(TEXT("the archive's library is gone"), Music->HasCatalogue());
    TestTrue(TEXT("the prepared cue stays listed, the archive's does not"), Music->GetCues().Num() == 1 && Music->GetCues()[0].Id == TEXT("prepared_cue"));
    TestTrue(TEXT("the list's revision moved"), Music->GetCuesRevision() != Revision);
    TestTrue(TEXT("no error"), Music->GetError().IsEmpty());

    // A cue read from the archive: an archive change stops it.
    Music->SetCatalogue(Library);
    TestTrue(TEXT("the archive cue is taken"), Music->Play(TEXT("archive_cue")));
    TestEqual(TEXT("... as the current one"), Music->GetCurrentId(), FString(TEXT("archive_cue")));
    Music->ResetArchive();
    TestTrue(TEXT("the archive cue is stopped"), Music->GetCurrentId().IsEmpty());
    // The prepared rows stay whatever the voice decision was (cross-review round 3): exactly the prepared cue.
    TArray<FString> Listed;
    for (const FSCMusicCue& Cue : Music->GetCues()) Listed.Add(Cue.Id);
    TestEqual(TEXT("exactly the prepared cue is listed"), FString::Join(Listed, TEXT(",")), FString(TEXT("prepared_cue")));

    // GAME-6: the wave given with SetPrepared loads through the streamable manager (no LoadObject in the tick): pending
    // or settled, and once the loader has run it is the sound wave the voice would play.
    {
        USoundWave* Loaded = nullptr;
        bool bSettled = Music->TakeLoadedWave(TEXT("prepared_cue"), Loaded);
        if (!bSettled)
        {
            TestNull(TEXT("a wave still loading is not handed out"), Loaded);
            FlushAsyncLoading();
            bSettled = Music->TakeLoadedWave(TEXT("prepared_cue"), Loaded);
        }
        TestTrue(TEXT("the prepared wave's load settles"), bSettled);
        TestNotNull(TEXT("... with the sound wave asset"), Loaded);
        TestTrue(TEXT("... named as the record names it"), Loaded && Loaded->GetPathName() == TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing"));
        USoundWave* Again = nullptr;
        if (!Music->TakeLoadedWave(TEXT("prepared_cue"), Again)) // taken once: a later request loads again
        {
            FlushAsyncLoading();
            Music->TakeLoadedWave(TEXT("prepared_cue"), Again);
        }
        TestTrue(TEXT("a later request gets the wave again"), Again == Loaded && Again != nullptr);
        USoundWave* None = Loaded;
        TestTrue(TEXT("a cue with no prepared wave settles with none"), Music->TakeLoadedWave(TEXT("archive_cue"), None) && None == nullptr);
    }

    // Leaving the world stops a prepared cue too.
    Music->Play(TEXT("prepared_cue"));
    Music->Stop();
    TestTrue(TEXT("stop ends a prepared cue"), Music->GetCurrentId().IsEmpty());
    Music->SetPrepared(FString(), {}); // its wave load is let go
    return !HasAnyErrors();
}
#endif // WITH_DEV_AUTOMATION_TESTS
