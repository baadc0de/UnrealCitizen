// Test only: an archive that answers from synthetic text (the records, XML files and MaterialEffects entries a cargo setup
// asks for), and a synthetic tractor record. No game data.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "SCArchive.h"

/** What is not in its maps answers as the archive does: an error. The rest of the archive's calls answer nothing. */
class FSCCargoTestArchive : public ISCArchive
{
public:
    TMap<FString, FString> Records, Xml, Entries;
    TArray<FString> Asked; // records and entries, in order
    /** The callback answers wait for Release, as the archive's come some frames after the question. */
    bool bHold = false;
    /** Gives the oldest answer held back; false: there is none. */
    bool Release()
    {
        if (Held.IsEmpty()) return false;
        const TFunction<void()> Next = MoveTemp(Held[0]);
        Held.RemoveAt(0);
        Next();
        return true;
    }

    virtual UE::Tasks::TTask<FSCTextResult> DataCoreRecord(const FString& Name) override
    {
        return UE::Tasks::MakeCompletedTask<FSCTextResult>(Answer(Records, Name));
    }
    virtual void DataCoreRecord(const FString& Name, TFunction<void(const FSCTextResult&)> OnDone) override { Give(Answer(Records, Name), MoveTemp(OnDone)); }
    virtual void P4kReadXml(const FString& Path, TFunction<void(const FSCTextResult&)> OnDone) override { Give(Answer(Xml, Path), MoveTemp(OnDone)); }
    virtual void MaterialEffect(const FString& Entry, TFunction<void(const FSCTextResult&)> OnDone) override { Give(Answer(Entries, Entry), MoveTemp(OnDone)); }

    using FProgress = TSharedRef<FSCExportProgress, ESPMode::ThreadSafe>;
    virtual UE::Tasks::TTask<FSCOpenResult> Open(const FString&, const FString&) override { return None<FSCOpenResult>(); }
    virtual UE::Tasks::TTask<FSCSearchResult> Search(const FString&, int32) override { return None<FSCSearchResult>(); }
    virtual UE::Tasks::TTask<FSCTextResult> ClipCatalogue(const FString&) override { return None<FSCTextResult>(); }
    virtual UE::Tasks::TTask<FSCExportResult> ExportDecomposed(const FString&, const FSCExportOptions&, FProgress) override { return None<FSCExportResult>(); }
    virtual UE::Tasks::TTask<FSCExportResult> ExportEnvironment(const FString&, const FSCExportOptions&, FProgress) override { return None<FSCExportResult>(); }
    virtual UE::Tasks::TTask<FSCExportResult> ExportKit(const FString&, FProgress) override { return None<FSCExportResult>(); }
    virtual UE::Tasks::TTask<FSCExportResult> ExportBiomePatch(const FString&, FProgress) override { return None<FSCExportResult>(); }
    virtual UE::Tasks::TTask<FSCTextResult> SearchEnvironments(const FString&, int32) override { return None<FSCTextResult>(); }
    virtual UE::Tasks::TTask<FSCTextResult> ViewerCatalog() override { return None<FSCTextResult>(); }
    virtual UE::Tasks::TTask<FSCExportResult> ExportPlayer(const FString&, const FString&, const TArray<FString>&, bool, FProgress) override { return None<FSCExportResult>(); }
    virtual UE::Tasks::TTask<FSCTextResult> MusicCatalogue() override { return None<FSCTextResult>(); }
    virtual UE::Tasks::TTask<FSCMusicBytesResult> MusicRead(const FString&) override { return None<FSCMusicBytesResult>(); }
    virtual UE::Tasks::TTask<FSCExportResult> ExportPlayerClips(const FString&, const TArray<FString>&, FProgress) override { return None<FSCExportResult>(); }
    virtual FSCCacheStats CacheStats() override { return {}; }
    virtual bool IsOpen() const override { return true; }
    virtual bool TakePanic(FText&) override { return false; }

private:
    TArray<TFunction<void()>> Held;
    void Give(FSCTextResult&& R, TFunction<void(const FSCTextResult&)>&& OnDone)
    {
        if (bHold) Held.Add([R = MoveTemp(R), OnDone = MoveTemp(OnDone)] { OnDone(R); });
        else OnDone(R);
    }
    template <typename T> static UE::Tasks::TTask<T> None() { return UE::Tasks::MakeCompletedTask<T>(); }
    FSCTextResult Answer(const TMap<FString, FString>& From, const FString& Key)
    {
        Asked.Add(Key);
        FSCTextResult R;
        const FString* Text = From.Find(Key);
        R.bOK = Text != nullptr;
        if (Text) R.Json = *Text;
        else R.Error = FText::FromString(FString::Printf(TEXT("nothing named \"%s\""), *Key));
        return R;
    }
};

/** A record in sc_datacore_record's shape with two tractor actions, "Other" and "Beam" (the one a test names). */
inline FString SCCargoTestTractorRecord()
{
    return TEXT(R"({"__record_name":"EntityClassDefinition.synthetic_tool","__type":"EntityClassDefinition","Components":[
        {"__type":"SSomething","fireActions":[{"__type":"SWeaponActionFireTractorBeamParams","name":"Other","maxForce":9,"fullStrengthDistance":9}]},
        {"__type":"SWeapon","aimAction":{"conditionalWeaponActions":[{"weaponAction":{"__type":"SWeaponActionFireTractorBeamParams","name":"Beam",
         "minForce":10,"maxForce":1000,"minDistance":0.25,"maxDistance":40,"fullStrengthDistance":2,"maxVolume":7,"maxAngle":35,"volumeForceCoefficient":0.5,
         "fireEffects":[{"__type":"SWeaponParticleEffectParams","firstPerson":{"__type":"GlobalResourceParticle","path":"g1|lib/a.muzzle"}}],
         "beamGroup":{"__type":"SBeamGroupParams","hitEffectName":"Custom_Hit","beamEffects":[{"__type":"SBeamEffectParams","particleEffect":{"__type":"GlobalResourceParticle","path":"g2|lib/a.beam"}}]},
         "beamStrengthValues":{"__type":"SWeaponActionFireTractorBeamStrengthValueParams","noTarget":0.1,"stable":0.9,"unstable":0.4,"impactInvalidTarget":0.2,"impactControllingTarget":0.8,"beamEffectBlendCoeff":3}}}]}}]})");
}
#endif
