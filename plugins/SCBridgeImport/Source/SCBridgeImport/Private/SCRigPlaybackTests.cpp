// Regression coverage for playback lifetime, sparse rig refresh, scope arbitration, and cyclic positions.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCClipCatalog.h"
#include "SCVehicle.h"
#include "SCRigComponent.h"
#include "SCAnimImporter.h"
#include "SCSkeletonBuilder.h"
#include "SCAudioSystem.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRigPlayback, "SCBridge.Rig.PlaybackLifecycle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRigPlayback::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    Vehicle->ClipCatalog = NewObject<USCClipCatalog>(Vehicle);
    for (int32 I = 0; I < 2; ++I)
    {
        FSCDerivedMesh Data;
        FSCRigNode Node;
        Node.SourceName = TEXT("Bone");
        Data.RigNodes.Add(Node);
        USkeleton* Skeleton;
        auto* Mesh = FSCSkeletonBuilder::Build(Data, Vehicle, Skeleton);
        FString Error;
        TestTrue(TEXT("empty socket rig"), FSCSkeletalMeshImporter::Build(Data, Mesh, Error));
        auto* Rig = NewObject<USCRigComponent>(Vehicle);
        Vehicle->AddInstanceComponent(Rig);
        Rig->SetSkeletalMesh(Mesh);
        Rig->RegisterComponent();
        Rig->ResetPose();
        Vehicle->Rigs.Add(Rig);
        Vehicle->SkeletalMeshes.Add(Mesh);
        FSCImportedClip Clip;
        Clip.Id = I == 0 ? TEXT("A") : TEXT("B");
        Clip.LastFrame = 2;
        Clip.Fps = 1;
        FSCClipBinding Binding;
        Binding.Mesh = Mesh;
        FSCBoneTrack Track;
        Track.Bone = 1;
        Track.bPosition = true;
        Track.Fps = 1;
        for (int32 Frame = 0; Frame <= 2; ++Frame)
            Track.Keys.Add(FTransform(FVector(Frame * 10, 0, 0)));
        Binding.Tracks.Add(Track);
        Clip.Bindings.Add(Binding);
        Vehicle->ClipCatalog->Clips.Add(Clip);
    }
    TestTrue(TEXT("start forward"), Vehicle->PlayClip(TEXT("A")));
    const uint64 Initial = Vehicle->PoseEvaluations;
    Vehicle->Tick(0);
    TestEqual(TEXT("zero delta keeps clip active"), Vehicle->Playback.Num(), 1);
    TestEqual(TEXT("zero delta does not refresh rigs"), Vehicle->PoseEvaluations, Initial);
    Vehicle->Tick(1);
    TestEqual(TEXT("only bound rig refreshed"), Vehicle->PoseEvaluations, Initial + 1);
    TestTrue(TEXT("one second sample"), Vehicle->Rigs[0]->LocalPose[1].GetTranslation().Equals(FVector(10, 0, 0)));
    Vehicle->Tick(1);
    TestEqual(TEXT("finished removed from active list"), Vehicle->Playback.Num(), 0);
    const uint64 Finished = Vehicle->PoseEvaluations;
    for (int32 I = 0; I < 120; ++I)
        Vehicle->Tick(1.f / 60);
    const uint64 IdleEvaluations = Vehicle->PoseEvaluations - Finished;
    TestEqual(TEXT("120 idle ticks cost zero rig evaluations"), Vehicle->PoseEvaluations, Finished);
    TestTrue(TEXT("endpoint held"), Vehicle->Rigs[0]->LocalPose[1].GetTranslation().Equals(FVector(20, 0, 0)));
    TestFalse(TEXT("idle actor tick disabled"), Vehicle->IsActorTickEnabled());
    TestTrue(TEXT("play disjoint rig"), Vehicle->PlayClip(TEXT("B")));
    Vehicle->Tick(1);
    TestTrue(TEXT("disjoint playback preserves held endpoint"), Vehicle->Rigs[0]->LocalPose[1].GetTranslation().Equals(FVector(20, 0, 0)));
    Vehicle->ResetPose();
    auto& Overlap = Vehicle->ClipCatalog->Clips[1].Bindings[0];
    const auto OtherMesh = Overlap.Mesh;
    Overlap.Mesh = Vehicle->SkeletalMeshes[0];
    Vehicle->PlayClip(TEXT("A"));
    Vehicle->SnapClip(TEXT("B"), true);
    const uint64 BeforeHiddenAdvance = Vehicle->PoseEvaluations;
    Vehicle->Tick(1);
    TestTrue(TEXT("newer held layer wins over older active layer"),
             Vehicle->Rigs[0]->LocalPose[1].GetTranslation().Equals(FVector(20, 0, 0)));
    TestEqual(TEXT("unchanged composed pose does not move socket children"), Vehicle->PoseEvaluations, BeforeHiddenAdvance);
    Overlap.Mesh = OtherMesh;
    Vehicle->ResetPose();
    auto Fragment = [](const TCHAR* Guid, const TCHAR* Tag, float Speed, float Weight) {
        FSCClipFragment F;
        F.Fragment = TEXT("Door");
        F.OptionId = Guid;
        F.Tags.Add(TEXT("Broad"));
        F.FragmentTags.Add(Tag);
        F.Scopes.Add(TEXT("DoorScope"));
        F.Speed = Speed;
        F.OptionWeight = Weight;
        return F;
    };
    auto& A = Vehicle->ClipCatalog->Clips[0];
    A.Fragments.Add(Fragment(TEXT("open"), TEXT("Open"), 1, 1));
    A.Fragments.Add(Fragment(TEXT("close"), TEXT("Close"), -1, 1));
    Vehicle->ClipCatalog->Clips[1].Fragments.Add(Fragment(TEXT("disabled"), TEXT("Open"), 1, 0));
    TestTrue(TEXT("broad tag picks a scope option"), Vehicle->PlayFragment(TEXT("Door"), TEXT("Broad")));
    TestEqual(TEXT("broad tag does not play opposite options together"), Vehicle->Playback.Num(), 1);
    TestEqual(TEXT("zero-weight option cannot win"), Vehicle->Playback[0].Clip, 0);
    Vehicle->ResetPose();
    TestTrue(TEXT("interact opens"), Vehicle->ToggleClip(TEXT("Door")));
    TestEqual(TEXT("open direction"), Vehicle->Playback[0].Speed, 1.f);
    TestTrue(TEXT("interact closes"), Vehicle->ToggleClip(TEXT("Door")));
    TestEqual(TEXT("close direction"), Vehicle->Playback[0].Speed, -1.f);
    Vehicle->Tick(0);
    TestEqual(TEXT("zero delta keeps reverse clip active"), Vehicle->Playback.Num(), 1);
    Vehicle->Tick(3);
    TestEqual(TEXT("reverse stops at zero"), Vehicle->Playback.Num(), 0);
    TestTrue(TEXT("reverse endpoint"), Vehicle->Rigs[0]->LocalPose[1].GetTranslation().IsNearlyZero());
    Vehicle->ResetPose();
    auto& OtherOption = Vehicle->ClipCatalog->Clips[1].Fragments[0];
    OtherOption.OptionWeight = 1;
    OtherOption.Scopes = {TEXT("OtherScope")};
    Vehicle->PlayFragment(TEXT("Door"), TEXT("Open"));
    TestEqual(TEXT("disjoint scopes play together"), Vehicle->Playback.Num(), 2);
    Vehicle->ResetPose();
    // One clip in two options of disjoint scopes is played once, in the scopes of both; for other characters, once for each.
    auto& FirstOption = Vehicle->ClipCatalog->Clips[0].Fragments[0];
    FSCClipFragment Twin = FirstOption;
    Twin.OptionId = TEXT("twin");
    Twin.Scopes = {TEXT("OtherScope")};
    OtherOption.OptionWeight = 0;
    Vehicle->ClipCatalog->Clips[0].Fragments.Add(Twin);
    Vehicle->PlayFragment(TEXT("Door"), TEXT("Open"));
    TestEqual(TEXT("one clip of two options plays once"), Vehicle->Playback.Num(), 1);
    TestEqual(TEXT("in the scopes of both"), Vehicle->Playback[0].Scopes.Num(), 2);
    Vehicle->ResetPose();
    Vehicle->Rigs[0]->ScopeContext = TEXT("GearFront");
    Vehicle->ClipCatalog->Clips[0].Fragments[0].Contexts = {TEXT("Self")};
    auto& Leg = Vehicle->ClipCatalog->Clips[0].Fragments.Last();
    Leg.Contexts = {TEXT("GearFront")};
    Leg.Speed = -1;
    Vehicle->PlayFragment(TEXT("Door"), TEXT("Open"));
    TestEqual(TEXT("the hull and the leg play it, each in its own direction"), Vehicle->Playback.Num(), 2);
    for (const FSCClipPlayback& P : Vehicle->Playback)
        TestEqual(TEXT("the rig follows its own option"), ASCVehicle::AppliesTo(P, Vehicle->Rigs[0]), P.Speed < 0);
    Vehicle->PlayFragment(TEXT("Door"), TEXT("Open"));
    TestEqual(TEXT("played again, each replaces its own"), Vehicle->Playback.Num() + Vehicle->HeldPlayback.Num(), 2);
    TestTrue(TEXT("a fragment for the leg alone"), Vehicle->PlayFragmentAt(TEXT("Door"), TEXT("Open"), Vehicle->Rigs[0]));
    TestTrue(TEXT("takes the leg's option"), Vehicle->Playback.ContainsByPredicate([](const FSCClipPlayback& P) { return P.bTargeted && P.Speed < 0; }));
    TestFalse(TEXT("and not the hull's"), Vehicle->Playback.ContainsByPredicate([](const FSCClipPlayback& P) { return P.bTargeted && P.Speed > 0; }));
    Vehicle->Rigs[0]->ScopeContext = NAME_None;
    Vehicle->ClipCatalog->Clips[0].Fragments.Pop();
    Vehicle->ClipCatalog->Clips[0].Fragments[0].Contexts.Reset();
    Vehicle->ResetPose();
    OtherOption.Scopes = {TEXT("DoorScope")};
    OtherOption.OptionWeight = 1000;
    int32 WeightedWins = 0;
    for (int32 I = 0; I < 32; ++I)
    {
        Vehicle->ResetPose();
        Vehicle->PlayFragment(TEXT("Door"), TEXT("Open"));
        TestEqual(TEXT("one alternative per scope"), Vehicle->Playback.Num(), 1);
        WeightedWins += Vehicle->Playback[0].Clip == 1;
    }
    TestTrue(TEXT("relative option weights affect selection"), WeightedWins >= 28);
    Vehicle->ResetPose();
    UE_LOG(LogTemp, Display, TEXT("PLAYBACK_REGRESSION idle_ticks=120 idle_evaluations=%llu active_after_finish=%d weighted_wins=%d/32"),
           IdleEvaluations, Vehicle->Playback.Num(), WeightedWins);
    Vehicle->Destroy();
    World->DestroyWorld(false);
    return true;
}
// WP-A1-4: the sounds of a fragment's options: when each starts, where, and what ends it.
namespace
{
class FFragmentTestDecoder final : public ISCAudioDecoder
{
public:
    bool Seek(uint64) override { return true; }
    int32 Read(float* Out, int32 Frames) override
    {
        FMemory::Memzero(Out, Frames * sizeof(float));
        return Frames;
    }
};

class FFragmentTestSource final : public FSCAudioSource
{
public:
    TUniquePtr<ISCAudioDecoder> NewDecoder() const override { return MakeUnique<FFragmentTestDecoder>(); }
    const TCHAR* Kind() const override { return TEXT("fixture"); }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSoundOnlyFragmentPlayback, "SCBridge.Audio.SoundOnlyFragment",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSoundOnlyFragmentPlayback::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    Vehicle->Manifest.Root.EntityName = TEXT("Fixture");
    Vehicle->ClipCatalog = NewObject<USCClipCatalog>(Vehicle);
    auto* Audio = USCAudioSubsystem::Get(Vehicle);
    if (!TestNotNull(TEXT("audio subsystem"), Audio))
    {
        World->DestroyWorld(false);
        return false;
    }

    auto Scene = MakeShared<FSCAudioScene>();
    Scene->Vehicle = Vehicle;
    FSCAudioNode& Node = Scene->Manifest.Nodes.AddDefaulted_GetRef();
    Node.Media = 1;
    Node.LoopCount = 1;
    Scene->Manifest.Media.Add(1).Seconds = 1;
    auto Source = MakeShared<FFragmentTestSource>();
    Source->Channels = 1;
    Source->Rate = 48000;
    Source->Frames = Source->DecodedEnd = 48000;
    Scene->Sources.Add(1, Source);
    FSCAudioTrigger& Trigger = Scene->Manifest.Triggers.Add(TEXT("fixture_motor"));
    Trigger.Status = TEXT("playable");
    Trigger.Play.AddDefaulted_GetRef().Root = 0;
    Audio->AddScene(Scene);
    Audio->bLog = true;

    FSCClipFragment F;
    F.Fragment = TEXT("Gear");
    F.FragmentTags = {TEXT("Deploy")};
    F.Scopes = {TEXT("Motor")};
    F.OptionId = TEXT("fixture_deploy");
    FSCFragmentSound& Sound = F.Sounds.AddDefaulted_GetRef();
    Sound.Trigger = TEXT("fixture_motor");
    Sound.Time = .5f;
    Sound.End = 1.f;
    FSCClipFragment Reverse = F;
    Reverse.FragmentTags = {TEXT("Retract")};
    Reverse.OptionId = TEXT("fixture_retract");
    Vehicle->ClipCatalog->SoundOnlyFragments = {F, Reverse};

    const auto Current = ESCFragmentStart::CurrentPose;
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Deploy"), nullptr, 1, ESCFragmentStart::HoldFirst);
    TestTrue(TEXT("the held start is silent"), Vehicle->GetFragmentSounds().IsEmpty());
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Deploy"), nullptr, 1, Current);
    TestEqual(TEXT("the held start can still start a cue"), Vehicle->GetFragmentSounds().Num(), 1);
    Vehicle->ResetPose();
    TestTrue(TEXT("hold accepts the order"), Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Deploy"), nullptr, 1, ESCFragmentStart::HoldLast));
    TestTrue(TEXT("a held option is silent"), Vehicle->GetFragmentSounds().IsEmpty());
    TestTrue(TEXT("recognises the order at rest"), Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Deploy"), nullptr, 1, Current));
    TestTrue(TEXT("a repeated held order stays silent"), Vehicle->GetFragmentSounds().IsEmpty());

    AddExpectedMessage(TEXT("AUDIO_PLAY trigger=fixture_motor media=1 emitter=\"Fixture:\""), ELogVerbosity::Display,
        EAutomationExpectedMessageFlags::Contains, 1);
    TestTrue(TEXT("the opposite transition starts"), Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Retract"), nullptr, 1, Current));
    Vehicle->Tick(.25f);
    TestTrue(TEXT("no fake clip and the cue waits"), Vehicle->Playback.IsEmpty() && Vehicle->GetFragmentSounds().Num() == 1 &&
        !Vehicle->GetFragmentSounds()[0].bPosted);
    Vehicle->Tick(.25f);
    TestTrue(TEXT("the cue posts at its start"), Vehicle->GetFragmentSounds().Num() == 1 && Vehicle->GetFragmentSounds()[0].Post != INDEX_NONE);
    Vehicle->Tick(.5f);
    TestTrue(TEXT("the cue stops at its authored end"), Vehicle->GetFragmentSounds().Num() == 1 &&
        Vehicle->GetFragmentSounds()[0].Post == INDEX_NONE && !Vehicle->IsActorTickEnabled());
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Retract"), nullptr, 1, Current);
    TestTrue(TEXT("a repeated order does not queue another cue"), !Vehicle->IsActorTickEnabled());
    Vehicle->Destroy();
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRigFragmentSounds, "SCBridge.Rig.FragmentSounds",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRigFragmentSounds::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    Vehicle->ClipCatalog = NewObject<USCClipCatalog>(Vehicle);
    // A hull with a door, a gear leg and a seat, each with a clip of four seconds.
    const TCHAR* Joints[] = {TEXT("Door"), TEXT("Foot"), TEXT("Chair")};
    const TCHAR* Contexts[] = {TEXT("Self"), TEXT("GearLeft"), TEXT("Self")};
    for (int32 I = 0; I < 3; ++I)
    {
        FSCDerivedMesh Data;
        FSCRigNode Node;
        Node.SourceName = Joints[I];
        Data.RigNodes.Add(Node);
        USkeleton* Skeleton;
        auto* Mesh = FSCSkeletonBuilder::Build(Data, Vehicle, Skeleton);
        FString Error;
        TestTrue(TEXT("rig"), FSCSkeletalMeshImporter::Build(Data, Mesh, Error));
        auto* Rig = NewObject<USCRigComponent>(Vehicle);
        Vehicle->AddInstanceComponent(Rig);
        Rig->SetSkeletalMesh(Mesh);
        if (I == 1) Rig->ScopeContext = Contexts[I];
        Rig->RegisterComponent();
        Rig->ResetPose();
        Vehicle->Rigs.Add(Rig);
        Vehicle->SkeletalMeshes.Add(Mesh);
        FSCImportedClip Clip;
        Clip.Id = Joints[I];
        Clip.LastFrame = 4;
        Clip.Fps = 1;
        FSCClipBinding Binding;
        Binding.Mesh = Mesh;
        FSCBoneTrack Track;
        Track.Bone = 1;
        Track.bPosition = true;
        Track.Fps = 1;
        for (int32 Frame = 0; Frame <= 4; ++Frame) Track.Keys.Add(FTransform(FVector(Frame * 10, 0, 0)));
        Binding.Tracks.Add(Track);
        Clip.Bindings.Add(Binding);
        for (const float Speed : {1.f, -1.f})
        {
            FSCClipFragment F;
            F.Fragment = I < 2 ? TEXT("Gear") : TEXT("Seat");
            F.FragmentTags.Add(Speed > 0 ? TEXT("Deploy") : TEXT("Retract"));
            F.Scopes = {Joints[I]};
            F.Contexts = {Contexts[I]};
            F.Speed = Speed;
            F.OptionId = FString::Printf(TEXT("%s%g"), Joints[I], Speed);
            F.AnimationNames.Add(Clip.Id);
            Clip.Fragments.Add(F);
        }
        Vehicle->ClipCatalog->Clips.Add(Clip);
    }
    USCRigComponent *Hull = Vehicle->Rigs[0], *Leg = Vehicle->Rigs[1], *Seat = Vehicle->Rigs[2];
    Vehicle->ClipCatalog->RootMesh = Hull->GetSkeletalMeshAsset();
    auto Sound = [](const TCHAR* Trigger, const TCHAR* Joint, float Time) {
        FSCFragmentSound S;
        S.Trigger = Trigger;
        S.Joint = FName(Joint);
        S.Time = Time;
        return S;
    };
    auto& Clips = Vehicle->ClipCatalog->Clips;
    Clips[0].Fragments[0].Sounds = {Sound(TEXT("lock"), TEXT(""), 0), Sound(TEXT("open"), TEXT("Door"), 1.5f), Sound(TEXT("late"), TEXT("Gone"), 9)};
    Clips[0].Fragments[1].Sounds = {Sound(TEXT("close"), TEXT("Door"), 0), Sound(TEXT("early"), TEXT("Door"), 1), Sound(TEXT("shut"), TEXT("Door"), 3)};
    Clips[1].Fragments[0].Sounds = {Sound(TEXT("foot"), TEXT("Foot"), 0), Sound(TEXT("bay"), TEXT("Door"), 0)};
    auto Find = [&](const TCHAR* Trigger) { return Vehicle->GetFragmentSounds().FindByPredicate([&](const FSCFragmentSoundPlay& P) { return P.Sound.Trigger == Trigger; }); };
    auto At = [&](const TCHAR* Trigger) { const FSCFragmentSoundPlay* P = Find(Trigger); return P && P->bPosted ? P->Rig.Get() : nullptr; };
    auto Num = [&] { return Vehicle->GetFragmentSounds().Num(); };

    Vehicle->PlayFragment(TEXT("Gear"), TEXT("Deploy"));
    TestEqual(TEXT("the sounds of both options"), Num(), 5);
    Vehicle->Tick(0.5f);
    TestTrue(TEXT("without a joint: at the vehicle"), At(TEXT("lock")) == Hull);
    TestTrue(TEXT("at the leg's joint"), At(TEXT("foot")) == Leg);
    TestTrue(TEXT("a joint of the hull, named by the leg's option"), At(TEXT("bay")) == Hull);
    TestTrue(TEXT("a later one waits"), Find(TEXT("open")) && !Find(TEXT("open"))->bPosted);
    Vehicle->Tick(1.25f);
    TestTrue(TEXT("until its time"), At(TEXT("open")) == Hull);
    Vehicle->Tick(3);
    TestTrue(TEXT("the clips are over, one sound is not"), Vehicle->Playback.IsEmpty() && Vehicle->IsActorTickEnabled() && !Find(TEXT("late"))->bPosted);
    Vehicle->Tick(5);
    TestTrue(TEXT("it comes, at the vehicle when its joint is gone"), At(TEXT("late")) == Hull);
    TestFalse(TEXT("then nothing is left to do"), Vehicle->IsActorTickEnabled());

    Vehicle->ResetPose();
    TestEqual(TEXT("a reset ends them all"), Num(), 0);
    Vehicle->PlayFragment(TEXT("Gear"), TEXT("Deploy"));
    Vehicle->Tick(0.5f);
    Vehicle->PlayFragment(TEXT("Gear"), TEXT("Retract"));
    TestTrue(TEXT("turned around: the new sounds in place of the old"), Num() == 3 && Find(TEXT("close")) && Find(TEXT("shut")) && !Find(TEXT("open")) && !Find(TEXT("foot")));

    // A door turned around two seconds into its four: the start's sound, not what lies in the part left out, the rest earlier.
    Vehicle->ResetPose();
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Deploy"), Hull);
    TestTrue(TEXT("only the hull's sounds for the hull"), Num() == 3 && !Find(TEXT("foot")));
    Vehicle->Tick(2);
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Retract"), Hull, 1, ESCFragmentStart::CurrentPose);
    TestTrue(TEXT("from the pose it shows"), Num() == 2 && Find(TEXT("close"))->Wait == 0 && FMath::IsNearlyEqual(Find(TEXT("shut"))->Wait, 1., 1e-3));
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Deploy"), Hull, 1, ESCFragmentStart::HoldLast);
    TestEqual(TEXT("a pose that is only held is silent, and takes the scopes"), Num(), 0);
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Deploy"), Hull, -1);
    TestEqual(TEXT("a fragment played backwards is silent"), Num(), 0);

    // A door sensor repeats its order: the sounds go on, none starts again, neither on the way nor at the end.
    auto Order = [&](const TCHAR* Tag) { Vehicle->PlayFragmentAt(TEXT("Gear"), Tag, Hull, 1, ESCFragmentStart::CurrentPose); };
    Vehicle->ResetPose();
    Order(TEXT("Deploy"));
    Vehicle->Tick(1);
    Order(TEXT("Deploy"));
    TestTrue(TEXT("repeated on the way"), Num() == 3 && Find(TEXT("lock"))->bPosted && FMath::IsNearlyEqual(Find(TEXT("open"))->Wait, 0.5, 1e-3));
    Vehicle->Tick(4);
    Order(TEXT("Deploy"));
    TestTrue(TEXT("repeated at the end"), Num() == 3 && Find(TEXT("lock"))->bPosted && Find(TEXT("open"))->bPosted);
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Deploy"), Hull, 1, ESCFragmentStart::HoldLast);
    Order(TEXT("Deploy"));
    TestEqual(TEXT("nor for a door that was open from the start"), Num(), 0);
    Order(TEXT("Retract"));
    TestTrue(TEXT("the other order has its sounds"), Num() == 3 && Find(TEXT("close")));

    // The next entry of its layer ends a sound, after the clip too.
    Vehicle->ResetPose();
    Clips[0].Fragments[1].Sounds[0].End = 6;
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Retract"), Hull, 2);
    Vehicle->Tick(2.5f);
    TestTrue(TEXT("it goes on after the clip"), Vehicle->Playback.IsEmpty() && Vehicle->IsActorTickEnabled() && FMath::IsNearlyEqual(Find(TEXT("close"))->Left, 0.5, 1e-3));
    Vehicle->Tick(1);
    TestTrue(TEXT("until its end"), !Vehicle->IsActorTickEnabled() && Find(TEXT("close"))->Left < 0);
    auto TurnedAround = [&](float End) {
        Vehicle->ResetPose();
        Clips[0].Fragments[1].Sounds[0].End = End;
        Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Deploy"), Hull);
        Vehicle->Tick(2);
        Order(TEXT("Retract"));
        const FSCFragmentSoundPlay* P = Find(TEXT("close"));
        return P ? P->Left : -1;
    };
    TestTrue(TEXT("turned around in the middle: sooner"), FMath::IsNearlyEqual(TurnedAround(3), 1., 1e-3));
    TestTrue(TEXT("over before the place where it turns: not at all"), TurnedAround(1.5f) < 0 && !Find(TEXT("close")) && Find(TEXT("shut")));

    // The whole vehicle's sounds and one rig's own replace each other where they pose the same rig.
    Vehicle->ResetPose();
    Vehicle->PlayFragment(TEXT("Gear"), TEXT("Deploy"));
    Vehicle->PlayFragmentAt(TEXT("Gear"), TEXT("Retract"), Hull);
    TestTrue(TEXT("the hull's, not the leg's"), Num() == 5 && Find(TEXT("close")) && !Find(TEXT("open")) && Find(TEXT("foot")));
    Vehicle->PlayFragment(TEXT("Gear"), TEXT("Deploy"));
    TestTrue(TEXT("and back"), Num() == 5 && !Find(TEXT("close")) && Find(TEXT("open")));

    // A seat that lacks the joint is still where its sound is, not the vehicle's origin.
    Clips[2].Fragments[0].Sounds = {Sound(TEXT("yoke"), TEXT("Gone"), 0), Sound(TEXT("chair"), TEXT("Chair"), 0)};
    Vehicle->PlayFragment(TEXT("Seat"), TEXT("Deploy"));
    Vehicle->Tick(0.1f);
    TestTrue(TEXT("at the seat"), At(TEXT("yoke")) == Seat && At(TEXT("chair")) == Seat);

    // A clip that something else played in between: the next order is a new one.
    auto Sit = [&] { Vehicle->PlayFragmentAt(TEXT("Seat"), TEXT("Deploy"), Seat, 1, ESCFragmentStart::CurrentPose); };
    Vehicle->ResetPose();
    Sit();
    Vehicle->Tick(5);
    Vehicle->PlayClipAt(2, nullptr, -1);
    Vehicle->Tick(5);
    Sit();
    TestTrue(TEXT("there again"), Num() == 2 && !Find(TEXT("chair"))->bPosted);

    // A separate scope with no clip plays in the same order as the animated scopes.
    FSCClipFragment Motor = Clips[0].Fragments[0];
    Motor.AnimationNames.Reset();
    Motor.OptionId = TEXT("Motor");
    Motor.Scopes = {TEXT("Motor")};
    Motor.Sounds = {Sound(TEXT("motor"), TEXT("Door"), .5f)};
    Vehicle->ClipCatalog->SoundOnlyFragments.Add(Motor);
    Vehicle->ResetPose();
    Vehicle->PlayFragment(TEXT("Gear"), TEXT("Deploy"));
    TestTrue(TEXT("both animated scopes and the sound-only scope"), Vehicle->Playback.Num() == 2 && Num() == 6 && Find(TEXT("motor")));
    Vehicle->Tick(.5f);
    TestTrue(TEXT("the motor's joint"), At(TEXT("motor")) == Hull);

    // Two parts with one clip: the sounds of both, once.
    FSCClipFragment Belt = Clips[2].Fragments[0];
    Belt.OptionId = TEXT("Belt");
    Belt.Scopes = {TEXT("Belt")};
    Belt.Sounds = {Sound(TEXT("belt"), TEXT("Chair"), 1)};
    Clips[2].Fragments.Add(Belt);
    Vehicle->ResetPose();
    Sit();
    TestTrue(TEXT("one clip, two parts"), Num() == 3 && Find(TEXT("yoke")) && Find(TEXT("belt")));
    Vehicle->Tick(2);
    Sit();
    TestTrue(TEXT("... repeated"), Num() == 3 && Find(TEXT("yoke"))->bPosted && Find(TEXT("belt"))->bPosted);
    Vehicle->Destroy();
    World->DestroyWorld(false);
    return true;
}
// WP-P5: two door geometries that share bone names (the C2's hold and top lift doors, CRUS_Starlifter_Lift_Doors.cga and
// _Lift_Doors_Top.cga: the hold clip moves the cage too, 80 frames; the top clip 50) bind both clips to both rigs. A door
// rig plays the clip authored for its own geometry (the clip's owner), else the vehicle's, never another item's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRigClipOwner, "SCBridge.Rig.FragmentPrefersOwnClip",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRigClipOwner::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    Vehicle->ClipCatalog = NewObject<USCClipCatalog>(Vehicle);
    const TCHAR* Owners[] = {TEXT("Objects/Synthetic/Lift_Doors.cga"), TEXT("Objects/Synthetic/Lift_Doors_Top.cga")};
    for (int32 I = 0; I < 2; ++I)
    {
        FSCDerivedMesh Data;
        FSCRigNode Node;
        Node.SourceName = TEXT("Door_Lift_Bottom");
        Data.RigNodes.Add(Node);
        USkeleton* Skeleton;
        auto* Mesh = FSCSkeletonBuilder::Build(Data, Vehicle, Skeleton);
        FString Error;
        TestTrue(TEXT("rig"), FSCSkeletalMeshImporter::Build(Data, Mesh, Error));
        auto* Rig = NewObject<USCRigComponent>(Vehicle);
        Vehicle->AddInstanceComponent(Rig);
        Rig->SetSkeletalMesh(Mesh);
        Rig->OwnerEntity = FString(TEXT("Data/")) + Owners[I]; // interior placements are named by their cgf_path
        Rig->RegisterComponent();
        Rig->ResetPose();
        Vehicle->Rigs.Add(Rig);
        Vehicle->SkeletalMeshes.Add(Mesh);
    }
    for (int32 I = 0; I < 2; ++I)
    {
        FSCImportedClip Clip;
        Clip.Id = I == 0 ? TEXT("hold_open") : TEXT("top_open");
        Clip.Owner = Owners[I];
        Clip.Items = {Clip.Owner};
        Clip.LastFrame = I == 0 ? 80 : 50;
        Clip.Fps = 30;
        for (USkeletalMesh* Mesh : Vehicle->SkeletalMeshes) // the shared bone binds the clip to both geometries
        {
            FSCClipBinding Binding;
            Binding.Mesh = Mesh;
            FSCBoneTrack Track;
            Track.Bone = 1;
            Track.bPosition = true;
            Track.Fps = 30;
            Track.Keys = {FTransform(FVector::ZeroVector), FTransform(FVector(0, -100, 0))};
            Binding.Tracks.Add(Track);
            Clip.Bindings.Add(Binding);
        }
        FSCClipFragment F;
        F.Fragment = TEXT("SCItemDoor");
        F.FragmentTags.Add(TEXT("Open"));
        F.Scopes = {TEXT("SCItemDoor"), TEXT("SyncedEntity"), TEXT("DoorUser")};
        F.Speed = 1;
        F.OptionWeight = 1;
        F.AnimationNames.Add(Clip.Id);
        F.OptionId = Clip.Id.ToString(); // two options of one fragment (the real fragments differ by their JSON)
        Clip.Fragments.Add(F);
        Vehicle->ClipCatalog->Clips.Add(Clip);
    }
    int32 Own[2] = {0, 0};
    for (int32 Try = 0; Try < 16; ++Try)
        for (int32 R = 0; R < 2; ++R)
        {
            Vehicle->ResetPose();
            TestTrue(TEXT("plays"), Vehicle->PlayFragmentAt(TEXT("SCItemDoor"), TEXT("Open"), Vehicle->Rigs[R]));
            Own[R] += Vehicle->Playback.Num() == 1 && Vehicle->Playback[0].Clip == R;
        }
    TestEqual(TEXT("the hold door plays its own clip"), Own[0], 16);
    TestEqual(TEXT("the top door plays its own clip"), Own[1], 16);

    // A door without a clip of its own is no door, and an order without a target moves only the clip's own part.
    auto* Left = Vehicle->Rigs[0].Get();
    auto* Right = Vehicle->Rigs[1].Get();
    const FName Door(TEXT("SCItemDoor")), Open(TEXT("Open"));
    Vehicle->ResetPose();
    const FString TopOwner = Right->OwnerEntity;
    Right->OwnerEntity = TEXT("hatch");
    TestTrue(TEXT("no clip of another item is eligible"), Vehicle->EligibleFragmentClips(Door, Open, Right).IsEmpty());
    TestFalse(TEXT("nor does it play"), Vehicle->PlayFragmentAt(Door, Open, Right));
    TestFalse(TEXT("nor by its index"), Vehicle->PlayClipAt(0, Right, 1.f));
    TestTrue(TEXT("the raw clip"), Vehicle->SnapClip(TEXT("hold_open"), true));
    TestEqual(TEXT("moves its own part"), Left->LocalPose[1].GetTranslation(), FVector(0, -100, 0));
    TestEqual(TEXT("and no other"), Right->LocalPose[1].GetTranslation(), FVector::ZeroVector);
    Vehicle->ResetPose();
    FSCImportedClip Shared = Vehicle->ClipCatalog->Clips[1];
    Shared.Id = TEXT("ship_open");
    Shared.Owner = TEXT("Ship");
    Shared.Items.Empty();
    Shared.Fragments[0].AnimationNames = {Shared.Id};
    Vehicle->ClipCatalog->Clips.Add(Shared);
    TestTrue(TEXT("the vehicle's clip plays on a part without its own"), Vehicle->EligibleFragmentClips(Door, Open, Right) == TArray<int32>{2});
    TestTrue(TEXT("and not on a part that has one"), Vehicle->EligibleFragmentClips(Door, Open, Left) == TArray<int32>{0});
    TestTrue(TEXT("plays the vehicle's"), Vehicle->PlayFragmentAt(Door, Open, Right));
    if (TestEqual(TEXT("one layer"), Vehicle->Playback.Num(), 1)) TestEqual(TEXT("of it"), Vehicle->Playback[0].Clip, 2);
    Vehicle->ClipCatalog->Clips[2].Items = {TEXT("bench"), TEXT("hatch")};
    TestTrue(TEXT("one that two parts share is for them"), Vehicle->EligibleFragmentClips(Door, Open, Right) == TArray<int32>{2});
    Vehicle->ClipCatalog->Clips[2].Items.Pop();
    TestTrue(TEXT("and for no other"), Vehicle->EligibleFragmentClips(Door, Open, Right).IsEmpty());
    Vehicle->ClipCatalog->Clips.Pop();
    Right->OwnerEntity = TopOwner;
    Vehicle->ResetPose();

    // Two loadout instances can share the same mesh and still receive separate clips.
    Right->SetSkeletalMesh(Left->GetSkeletalMeshAsset());
    Right->OwnerEntity = Left->OwnerEntity;
    Left->LoadoutPort = TEXT("wing/left");
    Right->LoadoutPort = TEXT("wing/right");
    Vehicle->PortRigs.Add(Left->LoadoutPort, Left);
    Vehicle->PortRigs.Add(Right->LoadoutPort, Right);
    Vehicle->ClipCatalog->Clips[0].ReceiverPorts = {Left->LoadoutPort};
    Vehicle->ClipCatalog->Clips[1].ReceiverPorts = {Right->LoadoutPort};
    Vehicle->ResetPose();
    TestFalse(TEXT("an explicit target cannot play the other mount's clip"), Vehicle->PlayClipAt(0, Right, 1.f));
    TestTrue(TEXT("raw id finds the left mount"), Vehicle->SnapClip(TEXT("hold_open"), true));
    TestEqual(TEXT("the receiver moved"), Left->LocalPose[1].GetTranslation(), FVector(0, -100, 0));
    TestEqual(TEXT("the identical mesh at a different port did not move"), Right->LocalPose[1].GetTranslation(), FVector::ZeroVector);
    TestTrue(TEXT("the right mount finds its own fragment"), Vehicle->PlayFragmentAt(TEXT("SCItemDoor"), TEXT("Open"), Right));
    if (TestEqual(TEXT("one right mount action"), Vehicle->Playback.Num(), 1))
        TestEqual(TEXT("the right clip plays"), Vehicle->Playback[0].Clip, 1);
    Vehicle->ResetPose();
    Vehicle->ClipCatalog->Clips[0].ReceiverPorts.Add(Right->LoadoutPort);
    TestTrue(TEXT("one scoped clip can address two parts together"), Vehicle->SnapClip(TEXT("hold_open"), true));
    TestTrue(TEXT("both of the host's receivers moved"),
        Left->LocalPose[1].GetTranslation() == FVector(0, -100, 0) && Right->LocalPose[1].GetTranslation() == FVector(0, -100, 0));
    Vehicle->Destroy();
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRigCyclic, "SCBridge.Rig.CyclicPositionAnchor",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRigCyclic::RunTest(const FString&)
{
    FSCDerivedMesh Data;
    FSCRigNode Node;
    Node.SourceName = TEXT("Bone");
    Node.Local = FTransform(FVector(10, 20, 30));
    Data.RigNodes.Add(Node);
    const FString Text =
        FString::Printf(TEXT("{\"bones\":{\"0x%X\":{\"position\":[[1,2,3],[2,4,6],[1,2,3]]}}}"), FSCClipSampling::BoneHash(TEXT("Bone")));
    TSharedPtr<FJsonObject> Json;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json);
    FSCImportedClip Clip;
    Clip.LastFrame = 2;
    Clip.bCyclic = true;
    FSCClipBinding Binding;
    FString Error;
    if (!TestTrue(TEXT("derive cyclic"), FSCAnimImporter::DeriveBinding(Json, Data, TEXT("test.glb"), Clip, Binding, Error))) return false;
    TestTrue(TEXT("first at bind"), Binding.Tracks[0].Keys[0].GetTranslation().Equals(FVector(10, 20, 30)));
    TestTrue(TEXT("middle bind plus delta"), Binding.Tracks[0].Keys[1].GetTranslation().Equals(FVector(210, 120, 330)));
    TestTrue(TEXT("last back at bind"), Binding.Tracks[0].Keys[2].GetTranslation().Equals(FVector(10, 20, 30)));
    Clip.bCyclic = false;
    TestTrue(TEXT("derive absolute"), FSCAnimImporter::DeriveBinding(Json, Data, TEXT("test.glb"), Clip, Binding, Error));
    TestTrue(TEXT("noncyclic stays absolute"), Binding.Tracks[0].Keys[0].GetTranslation().Equals(FVector(200, 100, 300)));
    return true;
}
#endif
